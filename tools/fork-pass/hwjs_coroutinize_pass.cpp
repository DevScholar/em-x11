#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/Analysis/CGSCCPassManager.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/DerivedTypes.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/InstIterator.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/Intrinsics.h"
#include "llvm/IR/Metadata.h"
#include "llvm/IR/Module.h"
#include "llvm/Passes/PassBuilder.h"
#include "llvm/Plugins/PassPlugin.h"
#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/raw_ostream.h"
#include "llvm/Transforms/Coroutines/CoroCleanup.h"
#include "llvm/Transforms/Coroutines/CoroEarly.h"
#include "llvm/Transforms/Coroutines/CoroSplit.h"

using namespace llvm;

namespace {

constexpr const char *kSuspendMarker = "hwjs_suspend";
constexpr const char *kForkMarker = "hwjs_fork";
constexpr const char *kForkRequest = "hwjs_kernel_request_fork";
constexpr const char *kForkResult = "hwjs_kernel_fork_result";
constexpr const char *kFrameRegister = "hwjs_register_frame";
constexpr const char *kFrameAllocator = "hwjs_alloc";
constexpr const char *kDriveHelper = "hwjs_drive_frame";
constexpr const char *kPrivateRegionTable = "hwjs_private_regions";
constexpr const char *kPrivateRegionCount = "hwjs_private_region_count";
constexpr const char *kSharedRegionTable = "hwjs_shared_regions";
constexpr const char *kSharedRegionCount = "hwjs_shared_region_count";
constexpr const char *kPrivateSection = "hwjs_private";
constexpr const char *kSharedSection = "hwjs_shared";
constexpr const char *kStackPointer = "__stack_pointer";
constexpr const char *kCoroutineSuffix = ".coro";
constexpr unsigned kPromiseAlignment = 4;
constexpr unsigned kFlagMarker = 1;
constexpr unsigned kFlagAddressTaken = 2;
constexpr unsigned kFlagPropagated = 4;

// Whole-module reproduction of the HardwareJS suspension wave. A function that
// calls the hwjs_suspend marker or a suspendable callee becomes a coroutine.
// Direct callee calls are rewritten as child frames that the caller drives
// after its own resume. Result and done state live in the coroutine promise,
// which CoroSplit places inside the frame. The original function is rebuilt as
// a driver with the original signature so existing callers stay valid.
struct HwjsCoroutinizePass : PassInfoMixin<HwjsCoroutinizePass> {
  explicit HwjsCoroutinizePass(bool allowBoundedSites)
      : allowBounded(allowBoundedSites) {}

  PreservedAnalyses run(Module &module, ModuleAnalysisManager &) {
    this->module = &module;
    collectFunctionInfo();
    propagateSuspendability();

    if (!validateSuspendableFunctions()) {
      return PreservedAnalyses::all();
    }
    reportBoundedSites();

    SmallVector<Function *, 8> order = computeTransformOrder();
    for (Function *function : order) {
      if (!transformFunction(*function)) {
        errs() << "[hwjs-coro] failed to transform " << function->getName()
               << "\n";
      }
    }

    if (!transformedFunctions.empty()) {
      emitKernelHelpers();
      emitDriveHelper();
      lowerRemainingIntrinsics();
    }
    if (hasForkCall) {
      emitRegionTable(kPrivateRegionTable, kPrivateRegionCount,
                      "hwjs.private.regions", false);
      emitRegionTable(kSharedRegionTable, kSharedRegionCount,
                      "hwjs.private.shared", true);
    }
    emitSummary();
    return PreservedAnalyses::none();
  }

  static bool isRequired() { return true; }

private:
  Module *module = nullptr;
  bool allowBounded = false;
  DenseMap<Function *, bool> hasMarkerFunction;
  DenseMap<Function *, bool> suspendableFunction;
  DenseMap<Function *, bool> addressTakenFunction;
  SmallVector<std::pair<Function *, std::string>, 8> boundedSites;
  SmallVector<Function *, 8> transformedFunctions;
  DenseMap<Function *, bool> jsPiFunction;
  bool hasForkCall = false;

  Function *getIntrinsic(Intrinsic::ID id) {
    return Intrinsic::getOrInsertDeclaration(module, id);
  }

  Function *getIntrinsic(Intrinsic::ID id, ArrayRef<Type *> types) {
    return Intrinsic::getOrInsertDeclaration(module, id, types);
  }

  static bool isSuspendMarkerCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == kSuspendMarker;
  }

  static bool isForkCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == kForkMarker;
  }

  // A JSPI function parks through a suspending import, which unwinds the wasm
  // stack instead of saving a frame. One function may use either mechanism, so
  // this list is what the pass refuses to mix with a frame marker.
  static bool isJsPiCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    if (callee == nullptr) {
      return false;
    }
    StringRef name = callee->getName();
    return name == "emscripten_sleep" || name == "emscripten_yield";
  }

  static bool canTransform(Function &function) {
    if (function.isDeclaration()) {
      return false;
    }
    if (!function.getReturnType()->isIntegerTy(32)) {
      return false;
    }
    for (Instruction &instruction : instructions(function)) {
      if (isa<InvokeInst>(instruction)) {
        return false;
      }
      if (auto *returnInst = dyn_cast<ReturnInst>(&instruction)) {
        Value *value = returnInst->getReturnValue();
        if (value == nullptr || !value->getType()->isIntegerTy(32)) {
          return false;
        }
      }
    }
    return true;
  }

  void collectFunctionInfo() {
    for (Function &function : *module) {
      if (function.isDeclaration()) {
        continue;
      }
      for (Instruction &instruction : instructions(function)) {
        auto *call = dyn_cast<CallBase>(&instruction);
        if (call == nullptr) {
          continue;
        }
        if (isSuspendMarkerCall(call)) {
          hasMarkerFunction[&function] = true;
          suspendableFunction[&function] = true;
        }
        if (isForkCall(call)) {
          hasForkCall = true;
          suspendableFunction[&function] = true;
        }
        if (isJsPiCall(call)) {
          jsPiFunction[&function] = true;
        }
      }
      for (User *user : function.users()) {
        auto *call = dyn_cast<CallBase>(user);
        if (call != nullptr && call->getCalledOperand() == &function) {
          continue;
        }
        addressTakenFunction[&function] = true;
      }
    }
  }

  void propagateSuspendability() {
    bool changed = true;
    while (changed) {
      changed = false;
      for (Function &function : *module) {
        if (function.isDeclaration() || suspendableFunction.lookup(&function)) {
          continue;
        }
        for (Instruction &instruction : instructions(function)) {
          auto *call = dyn_cast<CallBase>(&instruction);
          if (call == nullptr) {
            continue;
          }
          if (Function *callee = call->getCalledFunction()) {
            if (suspendableFunction.lookup(callee)) {
              suspendableFunction[&function] = true;
              changed = true;
              break;
            }
          }
        }
      }
    }
    collectIndirectSites();
  }

  // Indirect call sites are reported, not transformed. A call through a table
  // cannot park its caller, so the caller keeps normal call semantics and the
  // callee is driven to completion. Strict mode rejects these sites instead.
  void collectIndirectSites() {
    for (Function &function : *module) {
      if (function.isDeclaration()) {
        continue;
      }
      for (Instruction &instruction : instructions(function)) {
        auto *call = dyn_cast<CallBase>(&instruction);
        if (call == nullptr || call->getCalledFunction() != nullptr) {
          continue;
        }
        Function *target = findIndirectTarget(call);
        if (target == nullptr) {
          continue;
        }
        boundedSites.push_back(
            {&function, "indirect call may reach suspendable " +
                            target->getName().str()});
      }
    }
  }

  Function *findIndirectTarget(CallBase *call) {
    FunctionType *callType = call->getFunctionType();
    for (Function &candidate : *module) {
      if (candidate.isDeclaration() ||
          !addressTakenFunction.lookup(&candidate)) {
        continue;
      }
      if (candidate.getFunctionType() != callType) {
        continue;
      }
      if (suspendableFunction.lookup(&candidate)) {
        return &candidate;
      }
    }
    return nullptr;
  }

  bool callsJsPi(Function &function) {
    for (Instruction &instruction : instructions(function)) {
      auto *call = dyn_cast<CallBase>(&instruction);
      if (call == nullptr) {
        continue;
      }
      if (Function *callee = call->getCalledFunction()) {
        if (jsPiFunction.lookup(callee)) {
          return true;
        }
      }
    }
    return false;
  }

  bool validateSuspendableFunctions() {
    for (Function &function : *module) {
      if (function.isDeclaration() || !suspendableFunction.lookup(&function)) {
        continue;
      }
      if (jsPiFunction.lookup(&function) || callsJsPi(function)) {
        std::string message =
            "hwjs: function " + function.getName().str() +
            " mixes frame suspension with JSPI, pick one mechanism";
        report_fatal_error(Twine(message));
      }
      if (canTransform(function)) {
        continue;
      }
      if (!allowBounded) {
        std::string message =
            "hwjs: function " + function.getName().str() +
            " must suspend but its shape is not supported";
        report_fatal_error(Twine(message));
      }
      errs() << "[hwjs-coro] skip " << function.getName()
             << " shape not supported\n";
      suspendableFunction[&function] = false;
    }
    return true;
  }

  void reportBoundedSites() {
    if (boundedSites.empty()) {
      return;
    }
    for (auto &site : boundedSites) {
      errs() << "[hwjs-coro] bounded " << site.first->getName() << " reason "
             << site.second << "\n";
    }
    if (!allowBounded) {
      report_fatal_error(
          "hwjs: an indirect call may reach a suspendable function. Rebuild "
          "with hwjs-coroutinize-bounded to run the callee to completion");
    }
  }

  SmallVector<Function *, 8> computeTransformOrder() {
    SmallVector<Function *, 8> pending;
    for (Function &function : *module) {
      if (!function.isDeclaration() && suspendableFunction.lookup(&function)) {
        pending.push_back(&function);
      }
    }

    SmallVector<Function *, 8> order;
    SmallPtrSet<Function *, 8> scheduled;
    while (!pending.empty()) {
      bool progressed = false;
      for (auto iterator = pending.begin(); iterator != pending.end();
           ++iterator) {
        Function *function = *iterator;
        bool ready = true;
        for (Instruction &instruction : instructions(*function)) {
          auto *call = dyn_cast<CallBase>(&instruction);
          if (call == nullptr) {
            continue;
          }
          Function *callee = call->getCalledFunction();
          if (callee == nullptr || !suspendableFunction.lookup(callee)) {
            continue;
          }
          if (!scheduled.count(callee)) {
            ready = false;
            break;
          }
        }
        if (!ready) {
          continue;
        }
        order.push_back(function);
        scheduled.insert(function);
        pending.erase(iterator);
        progressed = true;
        break;
      }
      if (!progressed) {
        Function *function = pending.front();
        pending.erase(pending.begin());
        if (!allowBounded) {
          std::string message =
              "hwjs: recursive suspendable functions need bounded mode at " +
              function->getName().str();
          report_fatal_error(Twine(message));
        }
        errs() << "[hwjs-coro] cycle at " << function->getName()
               << ", callee calls stay bounded\n";
        scheduled.insert(function);
        order.push_back(function);
      }
    }
    return order;
  }

  bool transformFunction(Function &function) {
    LLVMContext &context = module->getContext();
    Type *pointerType = PointerType::get(context, 0);
    Type *int32Type = Type::getInt32Ty(context);
    StructType *promiseType = StructType::get(
        context, {int32Type, int32Type, pointerType, pointerType});

    std::string baseName = function.getName().str();
    FunctionType *originalType = function.getFunctionType();

    FunctionType *coroutineType =
        FunctionType::get(pointerType, originalType->params(), false);
    Function *coroutine = module->getFunction(baseName + kCoroutineSuffix);
    if (coroutine != nullptr) {
      if (!coroutine->isDeclaration() ||
          coroutine->getFunctionType() != coroutineType) {
        return false;
      }
    } else {
      coroutine = Function::Create(coroutineType, function.getLinkage(),
                                   function.getAddressSpace(),
                                   baseName + kCoroutineSuffix, module);
    }
    coroutine->splice(coroutine->begin(), &function);
    for (unsigned index = 0; index < function.arg_size(); ++index) {
      function.getArg(index)->replaceAllUsesWith(coroutine->getArg(index));
      coroutine->getArg(index)->setName(function.getArg(index)->getName());
    }
    coroutine->setAttributes(function.getAttributes());
    coroutine->setCallingConv(function.getCallingConv());
    coroutine->addFnAttr(Attribute::PresplitCoroutine);
    function.deleteBody();

    Function *coroId = getIntrinsic(Intrinsic::coro_id);
    Function *coroSize =
        getIntrinsic(Intrinsic::coro_size, {int32Type});
    Function *coroBegin = getIntrinsic(Intrinsic::coro_begin);
    Function *coroSave = getIntrinsic(Intrinsic::coro_save);
    Function *coroSuspend = getIntrinsic(Intrinsic::coro_suspend);
    Function *coroEnd = getIntrinsic(Intrinsic::coro_end);
    Function *coroPromise = getIntrinsic(Intrinsic::coro_promise);

    FunctionCallee allocator =
        module->getOrInsertFunction(kFrameAllocator, pointerType, int32Type);
    Constant *nullPointer =
        ConstantPointerNull::get(cast<PointerType>(pointerType));
    Value *tokenNone = ConstantTokenNone::get(context);

    BasicBlock &entry = coroutine->getEntryBlock();
    IRBuilder<> prologueBuilder(&*entry.getFirstInsertionPt());
    AllocaInst *promise =
        prologueBuilder.CreateAlloca(promiseType, nullptr, "hwjs.promise");
    promise->setAlignment(Align(kPromiseAlignment));
    prologueBuilder.CreateStore(
        prologueBuilder.getInt32(0),
        prologueBuilder.CreateStructGEP(promiseType, promise, 0));
    prologueBuilder.CreateStore(
        prologueBuilder.getInt32(0),
        prologueBuilder.CreateStructGEP(promiseType, promise, 1));
    prologueBuilder.CreateStore(
        nullPointer, prologueBuilder.CreateStructGEP(promiseType, promise, 2));
    Value *coroIdValue = prologueBuilder.CreateCall(
        coroId, {prologueBuilder.getInt32(kPromiseAlignment), promise,
                 nullPointer, nullPointer});
    Value *frameSize = prologueBuilder.CreateCall(coroSize, {});
    Value *frameMemory = prologueBuilder.CreateCall(allocator, {frameSize});
    Value *handle =
        prologueBuilder.CreateCall(coroBegin, {coroIdValue, frameMemory});
    FunctionCallee registerFrame = module->getOrInsertFunction(
        kFrameRegister, Type::getVoidTy(context), pointerType);
    prologueBuilder.CreateCall(registerFrame, {handle});

    // One shared cleanup block. Every suspend exits here and the ramp returns
    // the frame, while the resume function returns to its caller. This is the
    // canonical shape that makes a suspend actually yield.
    BasicBlock *exitBlock = BasicBlock::Create(context, "coro.exit", coroutine);
    IRBuilder<> exitBuilder(exitBlock);
    exitBuilder.CreateCall(coroEnd,
                           {handle, exitBuilder.getFalse(), tokenNone});
    exitBuilder.CreateRet(handle);

    SmallVector<CallInst *, 16> markerCalls;
    SmallVector<CallInst *, 16> forkCalls;
    SmallVector<CallInst *, 16> calleeCalls;
    for (Instruction &instruction : instructions(*coroutine)) {
      auto *call = dyn_cast<CallInst>(&instruction);
      if (call == nullptr) {
        continue;
      }
      if (isSuspendMarkerCall(call)) {
        markerCalls.push_back(call);
        continue;
      }
      if (isForkCall(call)) {
        forkCalls.push_back(call);
        continue;
      }
      Function *callee = call->getCalledFunction();
      if (callee == nullptr || !suspendableFunction.lookup(callee)) {
        continue;
      }
      Function *calleeCoroutine =
          module->getFunction(callee->getName().str() + kCoroutineSuffix);
      if (calleeCoroutine != nullptr && !calleeCoroutine->isDeclaration()) {
        calleeCalls.push_back(call);
      } else {
        boundedSites.push_back(
            {&function, "callee " + callee->getName().str() +
                            " is not transformed yet, call stays bounded"});
      }
    }

    for (CallInst *forkCall : forkCalls) {
      insertForkSuspend(forkCall, handle, coroSave, coroSuspend, exitBlock);
    }
    for (CallInst *markerCall : markerCalls) {
      insertMarkerSuspend(markerCall, handle, coroSave, coroSuspend, exitBlock);
    }
    for (CallInst *calleeCall : calleeCalls) {
      insertCalleeTrampoline(calleeCall, coroutine, handle, promiseType,
                             coroSave, coroSuspend, coroPromise, exitBlock);
    }

    if (!lowerReturns(coroutine, handle, exitBlock, promiseType,
                      coroPromise)) {
      return false;
    }

    // CoroSplit driven by the module to post order adaptor skips an internal
    // coroutine that has no uses, so the split needs a temporary reference.
    GlobalVariable *keepAlive =
        new GlobalVariable(*module, pointerType, false,
                           GlobalValue::InternalLinkage, coroutine,
                           "hwjs.split.keep." + baseName);
    runCoroutinePipeline();
    keepAlive->eraseFromParent();

    if (!addDriver(function, coroutine)) {
      return false;
    }
    transformedFunctions.push_back(&function);
    errs() << "[hwjs-coro] prepared " << baseName << "\n";
    return true;
  }

  void insertMarkerSuspend(CallInst *markerCall, Value *handle,
                           Function *coroSave, Function *coroSuspend,
                           BasicBlock *exitBlock) {
    BasicBlock *block = markerCall->getParent();
    BasicBlock *continuation =
        block->splitBasicBlock(markerCall, "marker.resume");
    markerCall->eraseFromParent();
    block->getTerminator()->eraseFromParent();

    IRBuilder<> builder(block);
    Value *saveToken = builder.CreateCall(coroSave, {handle});
    Value *state = builder.CreateCall(coroSuspend, {saveToken, builder.getFalse()});
    SwitchInst *suspendSwitch = builder.CreateSwitch(state, exitBlock, 2);
    suspendSwitch->addCase(builder.getInt8(0), continuation);
    suspendSwitch->addCase(builder.getInt8(1), exitBlock);
  }

  void insertForkSuspend(CallInst *forkCall, Value *handle, Function *coroSave,
                         Function *coroSuspend, BasicBlock *exitBlock) {
    LLVMContext &context = module->getContext();
    BasicBlock *block = forkCall->getParent();
    BasicBlock *continuation = block->splitBasicBlock(forkCall, "fork.resume");
    block->getTerminator()->eraseFromParent();

    IRBuilder<> builder(block);
    FunctionCallee request =
        module->getOrInsertFunction(kForkRequest, Type::getVoidTy(context));
    builder.CreateCall(request, {});
    Value *saveToken = builder.CreateCall(coroSave, {handle});
    Value *state = builder.CreateCall(coroSuspend, {saveToken, builder.getFalse()});
    SwitchInst *suspendSwitch = builder.CreateSwitch(state, exitBlock, 2);
    suspendSwitch->addCase(builder.getInt8(0), continuation);
    suspendSwitch->addCase(builder.getInt8(1), exitBlock);

    IRBuilder<> continuationBuilder(forkCall);
    FunctionCallee forkResult =
        module->getOrInsertFunction(kForkResult, forkCall->getType());
    Value *pid = continuationBuilder.CreateCall(forkResult, {});
    forkCall->replaceAllUsesWith(pid);
    forkCall->eraseFromParent();
  }

  void insertCalleeTrampoline(CallInst *call, Function *coroutine,
                              Value *handle, StructType *promiseType,
                              Function *coroSave, Function *coroSuspend,
                              Function *coroPromise, BasicBlock *exitBlock) {
    LLVMContext &context = module->getContext();
    Type *pointerType = PointerType::get(context, 0);
    Type *int32Type = Type::getInt32Ty(context);

    Function *callee = call->getCalledFunction();
    Function *calleeCoroutine =
        module->getFunction(callee->getName().str() + kCoroutineSuffix);
    if (calleeCoroutine == nullptr) {
      return;
    }

    BasicBlock *block = call->getParent();
    BasicBlock *site = block->splitBasicBlock(call, "call.site");
    BasicBlock *rest =
        site->splitBasicBlock(std::next(call->getIterator()), "child.rest");
    site->getTerminator()->eraseFromParent();

    SmallVector<Value *, 4> arguments;
    for (Value *argument : call->args()) {
      arguments.push_back(argument);
    }

    IRBuilder<> builder(site);
    Value *childHandle = builder.CreateCall(calleeCoroutine, arguments);
    // The child handle lives in the promise, not in an anonymous spill slot,
    // so a relocation pass can find the pointer by a known offset.
    Value *selfPromise = builder.CreateCall(
        coroPromise,
        {handle, builder.getInt32(kPromiseAlignment), builder.getFalse()});
    builder.CreateStore(
        childHandle, builder.CreateStructGEP(promiseType, selfPromise, 2));
    Value *saveToken = builder.CreateCall(coroSave, {handle});
    Value *state = builder.CreateCall(coroSuspend, {saveToken, builder.getFalse()});
    SwitchInst *suspendSwitch = builder.CreateSwitch(state, exitBlock, 2);
    suspendSwitch->addCase(builder.getInt8(0), rest);
    suspendSwitch->addCase(builder.getInt8(1), exitBlock);

    // The scheduler, not this frame, resumes the child. By the time control
    // returns here the child has reported done, so the result is final. The
    // slot is cleared so the next park is not mistaken for a child call.
    IRBuilder<> restBuilder(rest);
    restBuilder.SetInsertPoint(rest, rest->begin());
    Value *resumePromise = restBuilder.CreateCall(
        coroPromise, {handle, restBuilder.getInt32(kPromiseAlignment),
                      restBuilder.getFalse()});
    Value *childSlot =
        restBuilder.CreateStructGEP(promiseType, resumePromise, 2);
    Value *child = restBuilder.CreateLoad(pointerType, childSlot);
    restBuilder.CreateStore(
        ConstantPointerNull::get(cast<PointerType>(pointerType)), childSlot);
    Value *childPromise = restBuilder.CreateCall(
        coroPromise, {child, restBuilder.getInt32(kPromiseAlignment),
                      restBuilder.getFalse()});
    Value *result = restBuilder.CreateLoad(
        int32Type, restBuilder.CreateStructGEP(promiseType, childPromise, 1));

    call->replaceAllUsesWith(result);
    call->eraseFromParent();
  }

  bool lowerReturns(Function *coroutine, Value *handle, BasicBlock *exitBlock,
                    StructType *promiseType, Function *coroPromise) {
    LLVMContext &context = module->getContext();
    Type *int32Type = Type::getInt32Ty(context);

    SmallVector<ReturnInst *, 8> returns;
    for (Instruction &instruction : instructions(*coroutine)) {
      auto *returnInst = dyn_cast<ReturnInst>(&instruction);
      if (returnInst == nullptr || returnInst->getParent() == exitBlock) {
        continue;
      }
      returns.push_back(returnInst);
    }
    if (returns.empty()) {
      return false;
    }

    BasicBlock *returnBlock =
        BasicBlock::Create(context, "coro.return", coroutine);
    PHINode *resultPhi = PHINode::Create(
        int32Type, returns.size(), "hwjs.result", returnBlock);
    for (ReturnInst *returnInst : returns) {
      Value *value = returnInst->getReturnValue();
      if (value == nullptr || !value->getType()->isIntegerTy(32)) {
        return false;
      }
      resultPhi->addIncoming(value, returnInst->getParent());
      IRBuilder<> returnBuilder(returnInst);
      returnBuilder.CreateBr(returnBlock);
      returnInst->eraseFromParent();
    }

    IRBuilder<> builder(returnBlock);
    builder.SetInsertPoint(returnBlock, returnBlock->getFirstNonPHIIt());
    Value *promise = builder.CreateCall(
        coroPromise,
        {handle, builder.getInt32(kPromiseAlignment), builder.getFalse()});
    builder.CreateStore(builder.getInt32(1),
                        builder.CreateStructGEP(promiseType, promise, 0));
    builder.CreateStore(resultPhi,
                        builder.CreateStructGEP(promiseType, promise, 1));
    builder.CreateBr(exitBlock);
    return true;
  }

  bool addDriver(Function &function, Function *coroutine) {
    LLVMContext &context = module->getContext();
    Type *pointerType = PointerType::get(context, 0);
    Type *int32Type = Type::getInt32Ty(context);

    if (module->getFunction(coroutine->getName().str() + ".resume") == nullptr) {
      errs() << "[hwjs-coro] missing resume for " << coroutine->getName()
             << "\n";
      return false;
    }

    BasicBlock *entry = BasicBlock::Create(context, "entry", &function);
    IRBuilder<> builder(entry);
    SmallVector<Value *, 4> arguments;
    for (Argument &argument : function.args()) {
      arguments.push_back(&argument);
    }
    Value *handle = builder.CreateCall(coroutine, arguments);
    FunctionCallee drive = module->getOrInsertFunction(
        kDriveHelper, int32Type, pointerType);
    Value *result = builder.CreateCall(drive, {handle});
    builder.CreateRet(result);

    errs() << "[hwjs-coro] driver " << function.getName() << "\n";
    return true;
  }

  void runCoroutinePipeline() {
    LoopAnalysisManager loopAnalyses;
    FunctionAnalysisManager functionAnalyses;
    CGSCCAnalysisManager cgsccAnalyses;
    ModuleAnalysisManager moduleAnalyses;

    PassBuilder passBuilder;
    passBuilder.registerModuleAnalyses(moduleAnalyses);
    passBuilder.registerCGSCCAnalyses(cgsccAnalyses);
    passBuilder.registerFunctionAnalyses(functionAnalyses);
    passBuilder.registerLoopAnalyses(loopAnalyses);
    passBuilder.crossRegisterProxies(loopAnalyses, functionAnalyses,
                                     cgsccAnalyses, moduleAnalyses);

    ModulePassManager modulePassManager;
    modulePassManager.addPass(CoroEarlyPass());
    modulePassManager.addPass(
        createModuleToPostOrderCGSCCPassAdaptor(CoroSplitPass()));
    modulePassManager.addPass(CoroCleanupPass());
    modulePassManager.run(*module, moduleAnalyses);
  }

  // Drivers are created after their coroutine is split, so their coro.promise
  // and coro.resume calls are still intrinsics. CoroSplit only lowers those in
  // a module that contains a coroutine, so the pass adds a placeholder
  // coroutine, runs the pipeline once more and then removes it.
  // The kernel is plain C and must not depend on the frame layout. These
  // accessors isolate it from CoroSplit's offsets.
  void emitKernelHelpers() {
    LLVMContext &context = module->getContext();
    Type *pointerType = PointerType::get(context, 0);
    Type *int32Type = Type::getInt32Ty(context);
    StructType *promiseType = StructType::get(
        context, {int32Type, int32Type, pointerType, pointerType});
    Function *coroPromise = getIntrinsic(Intrinsic::coro_promise);
    Function *coroResume = getIntrinsic(Intrinsic::coro_resume);

    Function *promiseFunction = module->getFunction("hwjs_frame_promise");
    if (promiseFunction == nullptr) {
      promiseFunction = Function::Create(
          FunctionType::get(pointerType, {pointerType}, false),
          GlobalValue::ExternalLinkage, "hwjs_frame_promise", module);
    }
    if (promiseFunction->isDeclaration()) {
      promiseFunction->getArg(0)->setName("frame");
      BasicBlock *entry = BasicBlock::Create(context, "entry", promiseFunction);
      IRBuilder<> builder(entry);
      Value *promise = builder.CreateCall(
          coroPromise, {promiseFunction->getArg(0),
                        builder.getInt32(kPromiseAlignment), builder.getFalse()});
      builder.CreateRet(promise);
    }

    Function *resumeFunction = module->getFunction("hwjs_frame_resume");
    if (resumeFunction == nullptr) {
      resumeFunction = Function::Create(
          FunctionType::get(Type::getVoidTy(context), {pointerType}, false),
          GlobalValue::ExternalLinkage, "hwjs_frame_resume", module);
    }
    if (resumeFunction->isDeclaration()) {
      resumeFunction->getArg(0)->setName("frame");
      BasicBlock *entry = BasicBlock::Create(context, "entry", resumeFunction);
      IRBuilder<> builder(entry);
      builder.CreateCall(coroResume, {resumeFunction->getArg(0)});
      builder.CreateRetVoid();
    }

    const struct {
      const char *name;
      unsigned field;
    } accessors[] = {{"hwjs_frame_done", 0}, {"hwjs_frame_result", 1}};
    for (const auto &accessor : accessors) {
      Function *accessorFunction = module->getFunction(accessor.name);
      if (accessorFunction == nullptr) {
        accessorFunction = Function::Create(
            FunctionType::get(int32Type, {pointerType}, false),
            GlobalValue::ExternalLinkage, accessor.name, module);
      }
      if (!accessorFunction->isDeclaration()) {
        continue;
      }
      accessorFunction->getArg(0)->setName("frame");
      BasicBlock *entry = BasicBlock::Create(context, "entry", accessorFunction);
      IRBuilder<> builder(entry);
      Value *promise =
          builder.CreateCall(promiseFunction, {accessorFunction->getArg(0)});
      Value *slot = builder.CreateStructGEP(promiseType, promise, accessor.field);
      builder.CreateRet(builder.CreateLoad(int32Type, slot));
    }

    Function *childFunction = module->getFunction("hwjs_frame_child");
    if (childFunction == nullptr) {
      childFunction = Function::Create(
          FunctionType::get(pointerType, {pointerType}, false),
          GlobalValue::ExternalLinkage, "hwjs_frame_child", module);
    }
    if (childFunction->isDeclaration()) {
      childFunction->getArg(0)->setName("frame");
      BasicBlock *entry = BasicBlock::Create(context, "entry", childFunction);
      IRBuilder<> builder(entry);
      Value *promise =
          builder.CreateCall(promiseFunction, {childFunction->getArg(0)});
      Value *slot = builder.CreateStructGEP(promiseType, promise, 2);
      builder.CreateRet(builder.CreateLoad(pointerType, slot));
    }
  }

  // A directly called suspendable function has no kernel to schedule it, so
  // the emitted driver walks the tree itself. A frame parks with the child
  // handle in the promise, the child is driven to completion, and only then is
  // the parent resumed, which reads the finished result. The walk recurses, so
  // the tree depth is limited by the wasm stack in this path.
  void emitDriveHelper() {
    LLVMContext &context = module->getContext();
    Type *pointerType = PointerType::get(context, 0);
    Type *int32Type = Type::getInt32Ty(context);

    Function *drive = module->getFunction(kDriveHelper);
    if (drive == nullptr) {
      drive = Function::Create(
          FunctionType::get(int32Type, {pointerType}, false),
          GlobalValue::ExternalLinkage, kDriveHelper, module);
    }
    if (!drive->isDeclaration()) {
      return;
    }
    Function *doneFunction = module->getFunction("hwjs_frame_done");
    Function *resultFunction = module->getFunction("hwjs_frame_result");
    Function *childFunction = module->getFunction("hwjs_frame_child");
    Function *resumeFunction = module->getFunction("hwjs_frame_resume");
    if (doneFunction == nullptr || resultFunction == nullptr ||
        childFunction == nullptr || resumeFunction == nullptr) {
      return;
    }

    Value *frame = drive->getArg(0);
    BasicBlock *entry = BasicBlock::Create(context, "entry", drive);
    BasicBlock *loop = BasicBlock::Create(context, "loop", drive);
    BasicBlock *step = BasicBlock::Create(context, "child", drive);
    BasicBlock *spawn = BasicBlock::Create(context, "spawn", drive);
    BasicBlock *resume = BasicBlock::Create(context, "resume", drive);
    BasicBlock *finish = BasicBlock::Create(context, "finish", drive);

    IRBuilder<> entryBuilder(entry);
    entryBuilder.CreateBr(loop);

    IRBuilder<> loopBuilder(loop);
    Value *done = loopBuilder.CreateCall(doneFunction, {frame});
    Value *finished =
        loopBuilder.CreateICmpNE(done, loopBuilder.getInt32(0));
    loopBuilder.CreateCondBr(finished, finish, step);

    IRBuilder<> stepBuilder(step);
    Value *child = stepBuilder.CreateCall(childFunction, {frame});
    Value *hasChild = stepBuilder.CreateICmpNE(
        child, ConstantPointerNull::get(cast<PointerType>(pointerType)));
    stepBuilder.CreateCondBr(hasChild, spawn, resume);

    IRBuilder<> spawnBuilder(spawn);
    spawnBuilder.CreateCall(drive, {child});
    spawnBuilder.CreateBr(resume);

    IRBuilder<> resumeBuilder(resume);
    resumeBuilder.CreateCall(resumeFunction, {frame});
    resumeBuilder.CreateBr(loop);

    IRBuilder<> finishBuilder(finish);
    Value *result = finishBuilder.CreateCall(resultFunction, {frame});
    finishBuilder.CreateRet(result);
  }

  // Every mutable global outside the kernel belongs to one process. The kernel
  // copies those bytes at a fork and at every image switch, so the linker
  // resolves their addresses into a descriptor table the kernel can walk.
  // Shared state is either constant, explicitly sectioned as hwjs_shared, or
  // the stack pointer, which must stay one value for every process.
  static bool isPrivateGlobal(const GlobalVariable &global) {
    if (global.isDeclaration() || global.isConstant() ||
        global.hasAppendingLinkage()) {
      return false;
    }
    if (global.getName().starts_with("llvm.")) {
      return false;
    }
    if (global.getSection() == kSharedSection) {
      return false;
    }
    if (global.getName() == kStackPointer) {
      return false;
    }
    return true;
  }

  // Both tables have the same shape, an array of address and size pairs that
  // the linker resolves. The private table covers every mutable global the
  // pass can see. The shared table covers the kernel state, which the kernel
  // has to skip when it copies the whole static data span around a libc.
  void emitRegionTable(const char *tableName, const char *countName,
                       const char *arrayName, bool wantShared) {
    LLVMContext &context = module->getContext();
    Type *pointerType = PointerType::get(context, 0);
    Type *int32Type = Type::getInt32Ty(context);
    StructType *regionType = StructType::get(context, {pointerType, int32Type});
    const DataLayout &layout = module->getDataLayout();

    SmallVector<Constant *, 16> entries;
    for (GlobalVariable &global : module->globals()) {
      bool shared = global.getSection() == kSharedSection;
      if (wantShared ? (!shared || global.isDeclaration())
                     : (!isPrivateGlobal(global))) {
        continue;
      }
      if (!wantShared && global.getSection().empty()) {
        global.setSection(kPrivateSection);
      }
      unsigned size = layout.getTypeAllocSize(global.getValueType())
                          .getFixedValue();
      entries.push_back(ConstantStruct::get(
          regionType, {&global, ConstantInt::get(int32Type, size)}));
    }

    ArrayType *tableType = ArrayType::get(regionType, entries.size());
    auto *table = new GlobalVariable(
        *module, tableType, true, GlobalValue::InternalLinkage,
        ConstantArray::get(tableType, entries), arrayName);
    // The kernel declares both names, so the shapes here must match what C
    // produces for a pointer and a plain unsigned int.
    GlobalVariable *tablePointer = module->getNamedGlobal(tableName);
    if (tablePointer == nullptr) {
      tablePointer = new GlobalVariable(*module, pointerType, true,
                                        GlobalValue::ExternalLinkage, nullptr,
                                        tableName);
    }
    tablePointer->setInitializer(table);
    tablePointer->setConstant(true);

    GlobalVariable *count = module->getNamedGlobal(countName);
    if (count == nullptr) {
      count = new GlobalVariable(*module, int32Type, true,
                                 GlobalValue::ExternalLinkage, nullptr,
                                 countName);
    }
    count->setInitializer(ConstantInt::get(int32Type, entries.size()));
    count->setConstant(true);

    addUsedGlobals({table, tablePointer, count});

    errs() << "[hwjs-coro] " << tableName << " " << entries.size()
           << " regions\n";
  }

  void lowerRemainingIntrinsics() {
    LLVMContext &context = module->getContext();
    Type *pointerType = PointerType::get(context, 0);
    Type *int32Type = Type::getInt32Ty(context);
    Value *tokenNone = ConstantTokenNone::get(context);

    Function *anchor =
        Function::Create(FunctionType::get(pointerType, false),
                         GlobalValue::InternalLinkage, "hwjs.lower.anchor",
                         module);
    anchor->addFnAttr(Attribute::PresplitCoroutine);
    BasicBlock *entry = BasicBlock::Create(context, "entry", anchor);
    BasicBlock *resume = BasicBlock::Create(context, "resume", anchor);
    BasicBlock *suspend = BasicBlock::Create(context, "suspend", anchor);

    Function *coroId = getIntrinsic(Intrinsic::coro_id);
    Function *coroSize = getIntrinsic(Intrinsic::coro_size, {int32Type});
    Function *coroBegin = getIntrinsic(Intrinsic::coro_begin);
    Function *coroSuspend = getIntrinsic(Intrinsic::coro_suspend);
    Function *coroEnd = getIntrinsic(Intrinsic::coro_end);
    Constant *nullPointer =
        ConstantPointerNull::get(cast<PointerType>(pointerType));

    IRBuilder<> builder(entry);
    Value *id = builder.CreateCall(
        coroId, {builder.getInt32(kPromiseAlignment), nullPointer, nullPointer,
                 nullPointer});
    Value *size = builder.CreateCall(coroSize, {});
    FunctionCallee allocator = module->getOrInsertFunction(
        kFrameAllocator, pointerType, int32Type);
    Value *memory = builder.CreateCall(allocator, {size});
    Value *handle = builder.CreateCall(coroBegin, {id, memory});
    Value *state = builder.CreateCall(coroSuspend, {tokenNone, builder.getFalse()});
    SwitchInst *suspendSwitch = builder.CreateSwitch(state, suspend, 2);
    suspendSwitch->addCase(builder.getInt8(0), resume);
    suspendSwitch->addCase(builder.getInt8(1), suspend);

    IRBuilder<> resumeBuilder(resume);
    resumeBuilder.CreateCall(coroEnd, {handle, resumeBuilder.getFalse(), tokenNone});
    resumeBuilder.CreateRet(handle);
    IRBuilder<> suspendBuilder(suspend);
    suspendBuilder.CreateCall(coroEnd,
                              {handle, suspendBuilder.getTrue(), tokenNone});
    suspendBuilder.CreateRet(handle);

    runCoroutinePipeline();

    SmallVector<Function *, 4> helpers;
    std::string anchorName = anchor->getName().str();
    for (const char *suffix : {".resume", ".destroy", ".cleanup"}) {
      if (Function *helper = module->getFunction(anchorName + suffix)) {
        helpers.push_back(helper);
      }
    }
    anchor->eraseFromParent();
    for (Function *helper : helpers) {
      if (helper->use_empty()) {
        helper->eraseFromParent();
      }
    }
  }

  void addUsedGlobals(ArrayRef<GlobalVariable *> globals) {
    LLVMContext &context = module->getContext();
    Type *pointerType = PointerType::get(context, 0);
    SmallVector<Constant *, 8> entries;
    if (GlobalVariable *used = module->getNamedGlobal("llvm.used")) {
      if (auto *initializer = dyn_cast<ConstantArray>(used->getInitializer())) {
        for (Use &operand : initializer->operands()) {
          entries.push_back(cast<Constant>(operand.get()));
        }
      }
      used->eraseFromParent();
    }
    for (GlobalVariable *global : globals) {
      entries.push_back(global);
    }
    ArrayType *usedType = ArrayType::get(pointerType, entries.size());
    auto *used = new GlobalVariable(*module, usedType, false,
                                    GlobalValue::AppendingLinkage,
                                    ConstantArray::get(usedType, entries),
                                    "llvm.used");
    used->setSection("llvm.metadata");
  }

  void emitSummary() {
    if (transformedFunctions.empty()) {
      return;
    }
    LLVMContext &context = module->getContext();
    Type *pointerType = PointerType::get(context, 0);
    Type *int32Type = Type::getInt32Ty(context);

    SmallVector<Constant *, 8> tableEntries;
    SmallVector<Constant *, 8> flagEntries;
    NamedMDNode *namedMetadata =
        module->getOrInsertNamedMetadata("hwjs.suspendable");
    for (Function *function : transformedFunctions) {
      tableEntries.push_back(function);
      unsigned flags = 0;
      if (hasMarkerFunction.lookup(function)) {
        flags |= kFlagMarker;
      } else {
        flags |= kFlagPropagated;
      }
      if (addressTakenFunction.lookup(function)) {
        flags |= kFlagAddressTaken;
      }
      flagEntries.push_back(ConstantInt::get(int32Type, flags));
      namedMetadata->addOperand(
          MDNode::get(context, MDString::get(context, function->getName())));
    }

    ArrayType *tableType = ArrayType::get(pointerType, tableEntries.size());
    auto *table = new GlobalVariable(*module, tableType, true,
                                     GlobalValue::ExternalLinkage,
                                     ConstantArray::get(tableType, tableEntries),
                                     "hwjs_suspendable_table");
    ArrayType *flagType = ArrayType::get(int32Type, flagEntries.size());
    auto *flags = new GlobalVariable(*module, flagType, true,
                                     GlobalValue::ExternalLinkage,
                                     ConstantArray::get(flagType, flagEntries),
                                     "hwjs_suspendable_flags");
    auto *count = new GlobalVariable(
        *module, int32Type, true, GlobalValue::ExternalLinkage,
        ConstantInt::get(int32Type, tableEntries.size()),
        "hwjs_suspendable_count");

    addUsedGlobals({table, flags, count});

    errs() << "[hwjs-coro] summary " << tableEntries.size()
           << " suspendable functions " << jsPiFunction.size()
           << " jspi functions\n";
  }
};

} // namespace

extern "C" __attribute__((visibility("default"))) PassPluginLibraryInfo
llvmGetPassPluginInfo() {
  return {LLVM_PLUGIN_API_VERSION, "HwjsCoroutinize", "0.2.0",
          [](PassBuilder &passBuilder) {
            passBuilder.registerPipelineParsingCallback(
                [](StringRef name, ModulePassManager &modulePassManager,
                   ArrayRef<PassBuilder::PipelineElement>) {
                  if (name == "hwjs-coroutinize") {
                    modulePassManager.addPass(HwjsCoroutinizePass(false));
                    return true;
                  }
                  if (name == "hwjs-coroutinize-bounded") {
                    modulePassManager.addPass(HwjsCoroutinizePass(true));
                    return true;
                  }
                  return false;
                });
          }};
}
