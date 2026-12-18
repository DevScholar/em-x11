#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/Analysis/CGSCCPassManager.h"
#include "llvm/IR/Attributes.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/DerivedTypes.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/InstIterator.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/Intrinsics.h"
#include "llvm/IR/Metadata.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/PassManager.h"
#include "llvm/Passes/PassBuilder.h"
#include "llvm/Plugins/PassPlugin.h"
#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/raw_ostream.h"
#include "llvm/Transforms/Coroutines/CoroCleanup.h"
#include "llvm/Transforms/Coroutines/CoroEarly.h"
#include "llvm/Transforms/Coroutines/CoroSplit.h"

#include <type_traits>

using namespace llvm;

namespace {

constexpr const char *kSuspendMarker = "forkable_suspend";
constexpr const char *kForkMarker = "microkernel_fork";
constexpr const char *kWaitMarker = "microkernel_waitpid";
constexpr const char *kExecMarker = "microkernel_execve";
constexpr const char *kExecPathMarker = "microkernel_execve_path";
constexpr const char *kForkRequest = "microkernel_request_fork";
constexpr const char *kForkResult = "microkernel_fork_result";
constexpr const char *kWaitRequest = "microkernel_request_wait";
constexpr const char *kWaitResult = "microkernel_wait_result";
constexpr const char *kWaitStatus = "microkernel_wait_status";
constexpr const char *kWaitidRequest = "microkernel_request_waitid";
constexpr const char *kWaitInfo = "microkernel_wait_info";
constexpr const char *kExecRequest = "microkernel_request_exec";
constexpr const char *kExecPathRequest = "microkernel_request_exec_path";
constexpr const char *kPipeRequest = "microkernel_pipe";
constexpr const char *kPipe2Request = "microkernel_pipe2";
constexpr const char *kSignalRequest = "microkernel_signal";
constexpr const char *kKillRequest = "microkernel_kill";
constexpr const char *kRaiseRequest = "microkernel_raise";
constexpr const char *kSigactionRequest = "microkernel_sigaction";
constexpr const char *kSigprocmaskRequest = "microkernel_sigprocmask";
constexpr const char *kSigpendingRequest = "microkernel_sigpending";
constexpr const char *kSigreturnRequest = "microkernel_sigreturn";
constexpr const char *kSigsuspendRequest = "microkernel_request_sigsuspend";
constexpr const char *kSigsuspendResult = "microkernel_sigsuspend_result";
constexpr const char *kSigwaitRequest = "microkernel_request_sigwait";
constexpr const char *kSigwaitResult = "microkernel_sigwait_result";
constexpr const char *kDup2Request = "microkernel_dup2";
constexpr const char *kCloseRequest = "microkernel_close";
constexpr const char *kReadRequest = "microkernel_request_read";
constexpr const char *kReadResult = "microkernel_read_result";
constexpr const char *kWriteRequest = "microkernel_request_write";
constexpr const char *kWriteResult = "microkernel_write_result";
constexpr const char *kPollRequest = "microkernel_request_poll";
constexpr const char *kPollResult = "microkernel_poll_result";
constexpr const char *kSelectRequest = "microkernel_request_select";
constexpr const char *kSelectResult = "microkernel_select_result";
constexpr const char *kFcntlRequest = "microkernel_fcntl";
constexpr const char *kOpenRequest = "microkernel_request_open";
constexpr const char *kOpenResult = "microkernel_open_result";
constexpr const char *kLseekRequest = "microkernel_lseek";
constexpr const char *kUnlinkRequest = "microkernel_request_unlink";
constexpr const char *kUnlinkResult = "microkernel_unlink_result";
constexpr const char *kExitRequest = "microkernel_request_exit";
constexpr const char *kAtexitRequest = "microkernel_atexit";
constexpr const char *kCxaAtexitRequest = "microkernel_cxa_atexit";
constexpr const char *kFrameRegister = "microkernel_register_frame";
constexpr const char *kFrameAllocator = "microkernel_alloc";
constexpr const char *kDriveHelper = "forkable_drive_frame";
// The whole packed result, low half and high half together. A caller that
// reports an exit status narrows it once, where the status is taken.
constexpr const char *kFrameResultWide = "forkable_frame_result_wide";
// The end marker the exit suspend sets in the promise of the frame that is
// parking. A caller reads it to tell a child that returned from one that ended.
constexpr const char *kFrameEnded = "forkable_frame_ended";
constexpr const char *kPrivateRegionTable = "microkernel_state_private_regions";
constexpr const char *kPrivateRegionCount = "microkernel_private_region_count";
constexpr const char *kSharedRegionTable = "microkernel_shared_regions";
constexpr const char *kSharedRegionCount = "microkernel_shared_region_count";
constexpr const char *kPrivateSection = "microkernel_private";
constexpr const char *kSharedSection = "microkernel_shared";
constexpr const char *kStackPointer = "__stack_pointer";
constexpr const char *kCoroutineSuffix = ".coro";
constexpr unsigned kPromiseAlignment = 4;
// One promise layout carries every wasm value type. The result is two i32
// halves, so an i32, i64, float, double or pointer return needs no per type
// promise struct and no alignment above four.
constexpr unsigned kResultLowField = 1;
constexpr unsigned kResultHighField = 2;
constexpr unsigned kChildField = 3;
// The exit suspend sets this word before it parks. A frame whose body only
// calls exit has no return, so nothing ever stores done, and a driver that
// took the empty child slot as "not finished yet" resumed a coroutine that
// had already reached its final suspend. The marker is the end of the frame
// that done cannot report.
constexpr unsigned kEndedField = 5;
constexpr unsigned kFlagMarker = 1;
constexpr unsigned kFlagAddressTaken = 2;
constexpr unsigned kFlagPropagated = 4;

// Whole-module reproduction of the HardwareJS suspension wave. A function that
// calls the forkable_suspend marker or a suspendable callee becomes a coroutine.
// Direct callee calls are rewritten as child frames that the caller drives
// after its own resume. Result and done state live in the coroutine promise,
// which CoroSplit places inside the frame. The original function is rebuilt as
// a driver with the original signature so existing callers stay valid.
// The informational mixin changed name between the two LLVM trees in use, the
// one in this sandbox calls it PassInfoMixin and the one the archive line builds
// with calls it RequiredPassInfoMixin. The interface a pass has to carry is the
// name, the pipeline print and the required flag, so the pass declares those
// three and depends on neither name.
struct ForkablePassMixin {
  static StringRef name() { return "ForkableCoroutinizePass"; }

  void printPipeline(raw_ostream &stream,
                     function_ref<StringRef(StringRef)> mapClassName) {
    stream << mapClassName(name());
  }

  static bool isRequired() { return true; }
};

struct ForkableCoroutinizePass : ForkablePassMixin {
  explicit ForkableCoroutinizePass(bool allowBoundedSites)
      : allowBounded(allowBoundedSites) {}

  PreservedAnalyses run(Module &module, ModuleAnalysisManager &) {
    this->module = &module;
    collectFunctionInfo();
    propagateSuspendability();

    if (!validateSuspendableFunctions()) {
      return PreservedAnalyses::all();
    }
    // A function that was skipped cannot be a frame, so the functions that only
    // reached a suspend through it go back to a plain call. The recomputation
    // starts from the direct markers, which is why those are kept apart.
    propagateSuspendability();
    collectIndirectSites();
    reportBoundedSites();
    // sigreturn needs no frame, and a handler is a plain function that never
    // becomes a coroutine, so the call is lowered across the whole module
    // instead of inside the functions that get a frame. Doing it before the
    // transform means every frame body already holds the kernel call.
    lowerSigreturnCalls(module);
    lowerGroupCalls(module);

    SmallVector<Function *, 8> order = computeTransformOrder();
    for (Function *function : order) {
      if (!transformFunction(*function)) {
        errs() << "[forkable-coro] failed to transform " << function->getName()
               << "\n";
      }
    }

    if (!transformedFunctions.empty()) {
      emitKernelHelpers();
      emitDriveHelper();
      lowerRemainingIntrinsics();
    }
    // A module that links the kernel needs both tables even when it has no fork
    // call, because the kernel references them. The second instance is such a
    // module, it only runs the program the host starts there.
    Function *kernelRun = module.getFunction("microkernel_run");
    bool hasKernel = kernelRun != nullptr && !kernelRun->isDeclaration();
    if (hasForkCall || hasKernel) {
      emitRegionTable(kPrivateRegionTable, kPrivateRegionCount,
                      "forkable.private.regions", false);
      emitRegionTable(kSharedRegionTable, kSharedRegionCount,
                      "forkable.private.shared", true);
    }
    emitSummary();
    return PreservedAnalyses::none();
  }

  static bool isRequired() { return true; }

private:
  Module *module = nullptr;
  bool allowBounded = false;
  DenseMap<Function *, bool> hasMarkerFunction;
  DenseMap<Function *, bool> forkFunction;
  DenseMap<Function *, bool> waitFunction;
  DenseMap<Function *, bool> execFunction;
  DenseMap<Function *, bool> execPathFunction;
  DenseMap<Function *, bool> ioCallFunction;
  DenseMap<Function *, bool> suspendableFunction;
  DenseMap<Function *, bool> directSuspendFunction;
  DenseMap<Function *, bool> skippedFunction;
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
    if (callee == nullptr) {
      return false;
    }
    StringRef name = callee->getName();
    return name == kForkMarker || name == "fork";
  }

  // The marker and the two libc entry points share one lowering. wait has a
  // single argument and waits for any child, waitpid carries target and flags.
  static bool isExecCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == kExecMarker;
  }

  // The second instance form carries a path, an argument vector and an
  // environment vector. The libc `execve` entry point has the same shape, so it
  // shares the lowering and the marker stays as the low level name.
  static bool isExecPathCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    if (callee == nullptr) {
      return false;
    }
    StringRef name = callee->getName();
    return name == kExecPathMarker || name == "execve";
  }

  // The pipe and descriptor calls resolve against the kernel table instead of
  // the libc stub. read and write need a suspend because they can block.
  static bool isPipeCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == "pipe";
  }

  // pipe2 carries the open flags for the pair, including close on exec.
  static bool isPipe2Call(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == "pipe2";
  }

  // The kernel models a fixed set of signals by number, so only a constant in
  // that set is lowered. SIGUSR1, SIGUSR2, SIGPIPE, SIGTERM and SIGCHLD cover a
  // demo without turning every signal call into a kernel call, and the three
  // job control numbers are what a stopped or continued child needs. SIGKILL is
  // in the set so the kernel is the one table that answers for it, including the
  // refusal a signal call earns for a number that cannot be caught.
  static bool isModelledSignal(unsigned number) {
    return number == 9 || number == 10 || number == 12 || number == 13 ||
           number == 15 || number == 17 || number == 18 || number == 19 ||
           number == 20;
  }

  static bool isSignalCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    if (callee == nullptr || callee->getName() != "signal") {
      return false;
    }
    auto *number = dyn_cast<ConstantInt>(call->getArgOperand(0));
    return number != nullptr && isModelledSignal(number->getZExtValue());
  }

  // kill and raise only change the target signal table, so they are retargeted
  // without a suspend. Delivery happens at the target turn. Every kill call is
  // rewritten, and the kernel refuses a number it does not model with minus one
  // instead of falling through to the libc stub.
  // sigaction and sigprocmask touch only the kernel signal table, so they are
  // retargeted with their own signature. The kernel reads and writes the
  // caller struct and set in place while this image is active.
  static bool isSigactionCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == "sigaction";
  }

  static bool isSigprocmaskCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == "sigprocmask";
  }

  // sigpending reads the kernel pending mask into the caller set, so it is
  // retargeted like sigprocmask and needs no suspend.
  static bool isSigpendingCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == "sigpending";
  }

  // sigsuspend parks the frame until a signal arrives, so it takes the same
  // request and resume shape as read and wait.
  static bool isSigsuspendCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == "sigsuspend";
  }

  // sigwait, sigwaitinfo and sigtimedwait park until one of the signals in the
  // set is pending. The kernel removes the instance and fills the two possible
  // outputs, so the three calls share one request and differ only in which
  // result the kernel reports and in the timeout pointer sigtimedwait adds.
  static bool isSigwaitCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == "sigwait";
  }

  static bool isSigwaitinfoCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == "sigwaitinfo";
  }

  static bool isSigtimedwaitCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == "sigtimedwait";
  }

  static bool isKillCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == "kill";
  }

  static bool isRaiseCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == "raise";
  }

  static bool isDup2Call(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == "dup2";
  }

  // sigreturn is the call a three argument handler makes when it wants the mask
  // it wrote into its frame. It never appears in a libc header, so a program
  // declares it itself and the pass is what gives it a body.
  static bool isSigreturnCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && (callee->getName() == "sigreturn" ||
                                 callee->getName() == "rt_sigreturn");
  }

  static bool isCloseCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == "close";
  }

  static bool isReadCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == "read";
  }

  static bool isWriteCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == "write";
  }

  // poll and select wait on a set of descriptors, so they park the frame the
  // same way read and write do. fcntl only changes the descriptor table.
  static bool isPollCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == "poll";
  }

  static bool isSelectCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == "select";
  }

  static bool isFcntlCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    if (callee == nullptr) {
      return false;
    }
    StringRef name = callee->getName();
    return name == "fcntl" || name == "fcntl64";
  }

  // open resolves a name against the instance file table, so it never touches
  // the host file system. The libc entry point is variadic and the kernel form
  // takes a fixed third argument.
  static bool isOpenCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    if (callee == nullptr) {
      return false;
    }
    StringRef name = callee->getName();
    return name == "open" || name == "open64";
  }

  // lseek moves the offset of a file descriptor and unlink drops a name from
  // the instance file table, so both resolve against the kernel instead of the
  // host file system.
  static bool isLseekCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == "lseek";
  }

  static bool isUnlinkCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == "unlink";
  }

  // exit and _exit end the calling process and never return to their caller.
  // The pass parks the frame on a suspend the kernel never resumes, so the
  // statements after the call do not run and the parent sees the code through
  // waitpid. `_Exit` is the C11 spelling of the same entry point. The two names
  // differ in one thing here. `exit` flushes the stdio streams first and `_exit`
  // does not, so the request carries a flag word for the kernel.
  static bool isExitCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    if (callee == nullptr) {
      return false;
    }
    StringRef name = callee->getName();
    return name == "exit" || name == "_exit" || name == "_Exit";
  }

  static bool isFlushingExitCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == "exit";
  }

  // `atexit` and `__cxa_atexit` register a function that `exit` runs before the
  // process ends. The kernel keeps the table in the process entry so a fork
  // copies it, and both entry points have the same signature as the libc one,
  // so the call keeps its arguments and its result.
  static bool isAtexitCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == "atexit";
  }

  static bool isCxaAtexitCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == "__cxa_atexit";
  }

  static bool isWaitCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    if (callee == nullptr) {
      return false;
    }
    StringRef name = callee->getName();
    return name == kWaitMarker || name == "waitpid" || name == "wait";
  }

  // waitid parks the same way and fills a siginfo_t instead of a status word.
  // The id type and the id name the child, and the option bits decide which
  // events the call accepts.
  static bool isWaitidCall(const CallBase *call) {
    const Function *callee = call->getCalledFunction();
    return callee != nullptr && callee->getName() == "waitid";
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

  static StructType *getPromiseType(LLVMContext &context) {
    Type *int32Type = Type::getInt32Ty(context);
    Type *pointerType = PointerType::get(context, 0);
    return StructType::get(context, {int32Type, int32Type, int32Type,
                                     pointerType, pointerType, int32Type});
  }

  // A return value is widened to 64 bits, so one promise layout carries every
  // value type. A negative integer keeps its sign through the extension, a
  // float keeps its bit pattern, and a pointer becomes an integer.
  static Value *packResult(IRBuilder<> &builder, Value *value) {
    Type *type = value->getType();
    if (type->isIntegerTy()) {
      if (type->getIntegerBitWidth() < 64) {
        return builder.CreateSExt(value, builder.getInt64Ty());
      }
      return value;
    }
    if (type->isFloatTy()) {
      Value *bits = builder.CreateBitCast(value, builder.getInt32Ty());
      return builder.CreateZExt(bits, builder.getInt64Ty());
    }
    if (type->isDoubleTy()) {
      return builder.CreateBitCast(value, builder.getInt64Ty());
    }
    if (type->isPointerTy()) {
      return builder.CreatePtrToInt(value, builder.getInt64Ty());
    }
    return nullptr;
  }

  static Value *unpackResult(IRBuilder<> &builder, Value *bits, Type *type) {
    if (type->isVoidTy()) {
      return nullptr;
    }
    if (type->isIntegerTy()) {
      if (type->getIntegerBitWidth() < 64) {
        return builder.CreateTrunc(bits, type);
      }
      return bits;
    }
    if (type->isFloatTy()) {
      Value *low = builder.CreateTrunc(bits, builder.getInt32Ty());
      return builder.CreateBitCast(low, type);
    }
    if (type->isDoubleTy()) {
      return builder.CreateBitCast(bits, type);
    }
    if (type->isPointerTy()) {
      return builder.CreateIntToPtr(bits, type);
    }
    return nullptr;
  }

  static void storePackedResult(IRBuilder<> &builder, StructType *promiseType,
                                Value *promise, Value *packed) {
    Value *low = builder.CreateTrunc(packed, builder.getInt32Ty());
    Value *high = builder.CreateTrunc(
        builder.CreateLShr(packed, builder.getInt64(32)),
        builder.getInt32Ty());
    builder.CreateStore(
        low, builder.CreateStructGEP(promiseType, promise, kResultLowField));
    builder.CreateStore(
        high, builder.CreateStructGEP(promiseType, promise, kResultHighField));
  }

  static Value *loadPackedResult(IRBuilder<> &builder, StructType *promiseType,
                                 Value *promise) {
    Type *int32Type = builder.getInt32Ty();
    Value *low = builder.CreateLoad(
        int32Type,
        builder.CreateStructGEP(promiseType, promise, kResultLowField));
    Value *high = builder.CreateLoad(
        int32Type,
        builder.CreateStructGEP(promiseType, promise, kResultHighField));
    Value *wideLow = builder.CreateZExt(low, builder.getInt64Ty());
    Value *wideHigh = builder.CreateZExt(high, builder.getInt64Ty());
    return builder.CreateOr(
        wideLow, builder.CreateShl(wideHigh, builder.getInt64(32)));
  }

  static bool isValueReturnType(Type *type) {
    if (type->isVoidTy()) {
      return true;
    }
    if (type->isIntegerTy()) {
      return type->getIntegerBitWidth() <= 64;
    }
    return type->isFloatTy() || type->isDoubleTy() || type->isPointerTy();
  }

  // A function may return any type the verifier accepts. A value type fits the
  // 64 bit result cell, and everything else is handed back through a buffer the
  // caller owns. A struct return from the wasm C ABI arrives as an sret
  // parameter with a void return, which is not an indirect result at the IR
  // level because the caller already passed the buffer.
  static bool isIndirectReturnType(Type *type) {
    if (type->isVoidTy()) {
      return false;
    }
    return !isValueReturnType(type);
  }

  static bool isSupportedReturnType(Type *type) {
    return type->isVoidTy() || type->isFirstClassType() ||
           type->isStructTy();
  }

  static bool canTransform(Function &function) {
    if (function.isDeclaration()) {
      return false;
    }
    if (!isSupportedReturnType(function.getReturnType())) {
      return false;
    }
    for (Instruction &instruction : instructions(function)) {
      if (isa<InvokeInst>(instruction)) {
        return false;
      }
      if (auto *returnInst = dyn_cast<ReturnInst>(&instruction)) {
        Value *value = returnInst->getReturnValue();
        if (value == nullptr) {
          if (!function.getReturnType()->isVoidTy()) {
            return false;
          }
          continue;
        }
        if (value->getType() != function.getReturnType()) {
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
          forkFunction[&function] = true;
          suspendableFunction[&function] = true;
        }
        if (isExecCall(call)) {
          execFunction[&function] = true;
          suspendableFunction[&function] = true;
        }
        if (isExecPathCall(call)) {
          execPathFunction[&function] = true;
          suspendableFunction[&function] = true;
        }
        if (isPipeCall(call) || isPipe2Call(call) || isDup2Call(call) ||
            isCloseCall(call) || isReadCall(call) || isWriteCall(call)) {
          ioCallFunction[&function] = true;
          suspendableFunction[&function] = true;
        }
        if (isPollCall(call) || isSelectCall(call) || isSigsuspendCall(call)) {
          ioCallFunction[&function] = true;
          suspendableFunction[&function] = true;
        }
        // A name can belong to another instance, so open and unlink park the
        // frame until the host has resolved it.
        if (isOpenCall(call) || isUnlinkCall(call)) {
          ioCallFunction[&function] = true;
          suspendableFunction[&function] = true;
        }
        if (isWaitCall(call)) {
          waitFunction[&function] = true;
          suspendableFunction[&function] = true;
        }
        if (isWaitidCall(call)) {
          waitFunction[&function] = true;
          suspendableFunction[&function] = true;
        }
        // sigwait, sigwaitinfo and sigtimedwait park the frame until the kernel
        // has a signal to report, so a function that only calls one of them
        // still needs a frame. Without this the call stays the libc one and the
        // wait happens outside the kernel, which is what the sleep probe hit.
        if (isSigwaitCall(call) || isSigwaitinfoCall(call) ||
            isSigtimedwaitCall(call)) {
          waitFunction[&function] = true;
          suspendableFunction[&function] = true;
        }
        if (isExitCall(call)) {
          suspendableFunction[&function] = true;
        }
        if (isJsPiCall(call)) {
          jsPiFunction[&function] = true;
        }
      }
      for (User *user : function.users()) {
        // An alias is a second name for the symbol, not a pointer value.
        // Emscripten defines __main_void as an alias to main, and counting
        // that use would make main a candidate of its own indirect site and
        // turn a dispatch over the real targets into a cycle.
        if (isa<GlobalAlias>(user)) {
          continue;
        }
        auto *call = dyn_cast<CallBase>(user);
        if (call != nullptr && call->getCalledOperand() == &function) {
          continue;
        }
        addressTakenFunction[&function] = true;
      }
      // Only the markers above count as a direct suspend. Everything the walk
      // below adds is a caller of one, and that set has to be recomputable.
      if (suspendableFunction.lookup(&function)) {
        directSuspendFunction[&function] = true;
      }
    }
  }

  // The set is rebuilt from the direct markers on every call, so a function
  // that was skipped in validation does not stay marked through its callers.
  void propagateSuspendability() {
    for (Function &function : *module) {
      if (function.isDeclaration()) {
        continue;
      }
      suspendableFunction[&function] =
          directSuspendFunction.lookup(&function) &&
          !skippedFunction.lookup(&function);
    }
    bool changed = true;
    while (changed) {
      changed = false;
      for (Function &function : *module) {
        if (function.isDeclaration() || suspendableFunction.lookup(&function) ||
            skippedFunction.lookup(&function)) {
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
            continue;
          }
          // A call through a pointer can reach any candidate of its type, so a
          // single suspendable candidate is enough to make the caller a frame.
          // The dispatch at the site is built once every candidate is ordered.
          SmallVector<Function *, 4> candidates;
          collectIndirectCandidates(call, candidates);
          if (!candidates.empty()) {
            suspendableFunction[&function] = true;
            changed = true;
            break;
          }
        }
      }
    }
  }

  // An indirect call is a dispatch site when at least one candidate target is a
  // frame. The site compares the pointer against each candidate and parks the
  // caller on the candidate it matched, so the kernel can schedule that callee.
  // A pointer outside the candidate set keeps normal call semantics, which is
  // safe because no other function of this type is suspendable.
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
        SmallVector<Function *, 4> candidates;
        collectIndirectCandidates(call, candidates);
        if (candidates.empty()) {
          continue;
        }
        // A site in a function that validation skipped has no frame to park,
        // and a candidate without a supported shape has no coroutine to call.
        // Both are left to the bounded pipeline and stop strict mode.
        bool dispatchable = !skippedFunction.lookup(&function);
        for (Function *candidate : candidates) {
          if (!canTransform(*candidate) ||
              skippedFunction.lookup(candidate)) {
            dispatchable = false;
            break;
          }
        }
        if (dispatchable) {
          continue;
        }
        boundedSites.push_back(
            {&function, "indirect call has no frame for every candidate"});
      }
    }
  }

  // Every candidate target of an indirect call is a definition whose address is
  // taken, whose type is the call type, and which needs a frame. The set is
  // resolved in module order so the dispatch the pass builds is deterministic.
  void collectIndirectCandidates(CallBase *call,
                                 SmallVectorImpl<Function *> &candidates) {
    FunctionType *callType = call->getFunctionType();
    for (Function &candidate : *module) {
      if (candidate.isDeclaration() ||
          !addressTakenFunction.lookup(&candidate)) {
        continue;
      }
      if (candidate.getFunctionType() != callType) {
        continue;
      }
      if (!suspendableFunction.lookup(&candidate)) {
        continue;
      }
      candidates.push_back(&candidate);
    }
  }

  bool validateSuspendableFunctions() {
    for (Function &function : *module) {
      if (function.isDeclaration() || !suspendableFunction.lookup(&function)) {
        continue;
      }
      // A frame function may call a JSPI leaf, and the JSPI suspension then
      // holds the kernel turn until it resumes. The other direction cannot
      // work: a JSPI frame has no place to save the callee frame, so a JSPI
      // function that would need a frame is a stop, not a transform.
      bool hasFrameMarker = hasMarkerFunction.lookup(&function) ||
                            forkFunction.lookup(&function) ||
                            waitFunction.lookup(&function) ||
                            execFunction.lookup(&function) ||
                            execPathFunction.lookup(&function) ||
                            ioCallFunction.lookup(&function);
      if (hasFrameMarker && jsPiFunction.lookup(&function)) {
        std::string message =
            "forkable: function " + function.getName().str() +
            " mixes frame suspension with JSPI, pick one mechanism";
        report_fatal_error(Twine(message));
      }
      if (!hasFrameMarker && jsPiFunction.lookup(&function)) {
        std::string message =
            "forkable: function " + function.getName().str() +
            " is a JSPI function that would need a copied frame";
        report_fatal_error(Twine(message));
      }
      if (canTransform(function)) {
        continue;
      }
      // A value type travels in the 64 bit promise cell and a struct, vector or
      // wider scalar travels through a caller buffer, so every return type the
      // verifier accepts has a path. A shape the verifier rejects is the only
      // one left, and the function keeps its libc calls, which is reported
      // because a fork or exit inside it then acts on the whole instance.
      if (!isSupportedReturnType(function.getReturnType())) {
        errs() << "[forkable-coro] skip " << function.getName()
               << " return type has no result path\n";
        skippedFunction[&function] = true;
        continue;
      }
      if (!allowBounded) {
        std::string message =
            "forkable: function " + function.getName().str() +
            " must suspend but its shape is not supported";
        report_fatal_error(Twine(message));
      }
      errs() << "[forkable-coro] skip " << function.getName()
             << " shape not supported\n";
      skippedFunction[&function] = true;
    }
    return true;
  }

  void reportBoundedSites() {
    if (boundedSites.empty()) {
      return;
    }
    for (auto &site : boundedSites) {
      errs() << "[forkable-coro] bounded " << site.first->getName() << " reason "
             << site.second << "\n";
    }
    if (!allowBounded) {
      report_fatal_error(
          "forkable: an indirect call may reach a suspendable function. Rebuild "
          "with forkable-coroutinize-bounded to run the callee to completion");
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
          if (callee == nullptr) {
            // Every candidate the dispatch can call needs its coroutine before
            // the caller is transformed, the same way a direct callee does.
            SmallVector<Function *, 4> candidates;
            collectIndirectCandidates(call, candidates);
            for (Function *candidate : candidates) {
              if (!scheduled.count(candidate)) {
                ready = false;
                break;
              }
            }
            if (!ready) {
              break;
            }
            continue;
          }
          if (!suspendableFunction.lookup(callee)) {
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
              "forkable: recursive suspendable functions need bounded mode at " +
              function->getName().str();
          report_fatal_error(Twine(message));
        }
        errs() << "[forkable-coro] cycle at " << function->getName()
               << ", callee calls stay bounded\n";
        scheduled.insert(function);
        order.push_back(function);
      }
    }
    return order;
  }

  // A return value outside the 64 bit cell needs storage the caller owns. The
  // slot sits in the entry block so it is part of a coroutine frame and stays
  // valid across a suspend, and a plain driver keeps it on its own stack.
  AllocaInst *createResultSlot(Function *host, Type *type, const Twine &name) {
    BasicBlock &entry = host->getEntryBlock();
    IRBuilder<> builder(&entry, entry.begin());
    AllocaInst *slot = builder.CreateAlloca(type, nullptr, name);
    const DataLayout &layout = module->getDataLayout();
    slot->setAlignment(layout.getABITypeAlign(type));
    return slot;
  }

  bool transformFunction(Function &function) {
    LLVMContext &context = module->getContext();
    Type *pointerType = PointerType::get(context, 0);
    Type *int32Type = Type::getInt32Ty(context);
    StructType *promiseType = getPromiseType(context);

    std::string baseName = function.getName().str();
    FunctionType *originalType = function.getFunctionType();
    bool indirectResult = isIndirectReturnType(originalType->getReturnType());

    SmallVector<Type *, 8> coroutineParams(originalType->params());
    if (indirectResult) {
      coroutineParams.push_back(pointerType);
    }
    FunctionType *coroutineType =
        FunctionType::get(pointerType, coroutineParams, false);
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
    // The verifier requires an sret function to return void, and a coroutine
    // ramp returns the frame handle. The parameter still carries the caller
    // buffer the body writes the struct into, so only the attribute goes.
    if (function.hasStructRetAttr()) {
      AttributeList attributes = coroutine->getAttributes();
      for (unsigned index = 0; index < coroutine->arg_size(); ++index) {
        if (attributes.hasParamAttr(index, Attribute::StructRet)) {
          attributes =
              attributes.removeParamAttribute(context, index, Attribute::StructRet);
        }
      }
      coroutine->setAttributes(attributes);
    }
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
        prologueBuilder.CreateAlloca(promiseType, nullptr, "forkable.promise");
    promise->setAlignment(Align(kPromiseAlignment));
    prologueBuilder.CreateStore(
        prologueBuilder.getInt32(0),
        prologueBuilder.CreateStructGEP(promiseType, promise, 0));
    prologueBuilder.CreateStore(
        prologueBuilder.getInt32(0),
        prologueBuilder.CreateStructGEP(promiseType, promise, kResultLowField));
    prologueBuilder.CreateStore(
        prologueBuilder.getInt32(0),
        prologueBuilder.CreateStructGEP(promiseType, promise, kResultHighField));
    prologueBuilder.CreateStore(
        nullPointer,
        prologueBuilder.CreateStructGEP(promiseType, promise, kChildField));
    // The end marker starts clear. CoroSplit copies the promise into the frame
    // byte for byte, so a field the prologue never writes reaches the frame
    // with whatever the alloca held, and a driver reading it would stop before
    // the frame ran.
    prologueBuilder.CreateStore(
        prologueBuilder.getInt32(0),
        prologueBuilder.CreateStructGEP(promiseType, promise, kEndedField));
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
    SmallVector<CallInst *, 16> waitCalls;
    SmallVector<CallInst *, 16> waitidCalls;
    SmallVector<CallInst *, 16> execCalls;
    SmallVector<CallInst *, 16> execPathCalls;
    SmallVector<CallInst *, 16> pipeCalls;
    SmallVector<CallInst *, 16> pipe2Calls;
    SmallVector<CallInst *, 16> signalCalls;
    SmallVector<CallInst *, 16> killCalls;
    SmallVector<CallInst *, 16> raiseCalls;
    SmallVector<CallInst *, 16> sigactionCalls;
    SmallVector<CallInst *, 16> sigprocmaskCalls;
    SmallVector<CallInst *, 16> sigpendingCalls;
    SmallVector<CallInst *, 16> sigsuspendCalls;
    SmallVector<CallInst *, 16> sigwaitCalls;
    SmallVector<CallInst *, 16> sigwaitinfoCalls;
    SmallVector<CallInst *, 16> sigtimedwaitCalls;
    SmallVector<CallInst *, 16> dup2Calls;
    SmallVector<CallInst *, 16> closeCalls;
    SmallVector<CallInst *, 16> readCalls;
    SmallVector<CallInst *, 16> writeCalls;
    SmallVector<CallInst *, 16> pollCalls;
    SmallVector<CallInst *, 16> selectCalls;
    SmallVector<CallInst *, 16> fcntlCalls;
    SmallVector<CallInst *, 16> openCalls;
    SmallVector<CallInst *, 16> lseekCalls;
    SmallVector<CallInst *, 16> unlinkCalls;
    SmallVector<CallInst *, 16> exitCalls;
    SmallVector<CallInst *, 8> atexitCalls;
    SmallVector<CallInst *, 8> cxaAtexitCalls;
    SmallVector<CallInst *, 16> calleeCalls;
    SmallVector<CallInst *, 16> indirectCalls;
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
      if (isWaitCall(call)) {
        waitCalls.push_back(call);
        continue;
      }
      if (isWaitidCall(call)) {
        waitidCalls.push_back(call);
        continue;
      }
      if (isExecCall(call)) {
        execCalls.push_back(call);
        continue;
      }
      if (isExecPathCall(call)) {
        execPathCalls.push_back(call);
        continue;
      }
      if (isPipeCall(call)) {
        pipeCalls.push_back(call);
        continue;
      }
      if (isPipe2Call(call)) {
        pipe2Calls.push_back(call);
        continue;
      }
      if (isSignalCall(call)) {
        signalCalls.push_back(call);
        continue;
      }
      if (isKillCall(call)) {
        killCalls.push_back(call);
        continue;
      }
      if (isRaiseCall(call)) {
        raiseCalls.push_back(call);
        continue;
      }
      if (isSigactionCall(call)) {
        sigactionCalls.push_back(call);
        continue;
      }
      if (isSigprocmaskCall(call)) {
        sigprocmaskCalls.push_back(call);
        continue;
      }
      if (isSigpendingCall(call)) {
        sigpendingCalls.push_back(call);
        continue;
      }
      if (isSigsuspendCall(call)) {
        sigsuspendCalls.push_back(call);
        continue;
      }
      if (isSigwaitCall(call)) {
        sigwaitCalls.push_back(call);
        continue;
      }
      if (isSigwaitinfoCall(call)) {
        sigwaitinfoCalls.push_back(call);
        continue;
      }
      if (isSigtimedwaitCall(call)) {
        sigtimedwaitCalls.push_back(call);
        continue;
      }
      if (isDup2Call(call)) {
        dup2Calls.push_back(call);
        continue;
      }
      if (isCloseCall(call)) {
        closeCalls.push_back(call);
        continue;
      }
      if (isReadCall(call)) {
        readCalls.push_back(call);
        continue;
      }
      if (isWriteCall(call)) {
        writeCalls.push_back(call);
        continue;
      }
      if (isPollCall(call)) {
        pollCalls.push_back(call);
        continue;
      }
      if (isSelectCall(call)) {
        selectCalls.push_back(call);
        continue;
      }
      if (isFcntlCall(call)) {
        fcntlCalls.push_back(call);
        continue;
      }
      if (isOpenCall(call)) {
        openCalls.push_back(call);
        continue;
      }
      if (isLseekCall(call)) {
        lseekCalls.push_back(call);
        continue;
      }
      if (isUnlinkCall(call)) {
        unlinkCalls.push_back(call);
        continue;
      }
      if (isExitCall(call)) {
        exitCalls.push_back(call);
        continue;
      }
      if (isAtexitCall(call)) {
        atexitCalls.push_back(call);
        continue;
      }
      if (isCxaAtexitCall(call)) {
        cxaAtexitCalls.push_back(call);
        continue;
      }
      Function *callee = call->getCalledFunction();
      if (callee == nullptr) {
        // The dispatch can only be built against candidates whose coroutine
        // already exists. A candidate left behind by a cycle keeps the call
        // bounded, which is the path strict mode refuses before this point.
        SmallVector<Function *, 4> candidates;
        collectIndirectCandidates(call, candidates);
        bool ready = !candidates.empty();
        for (Function *candidate : candidates) {
          Function *candidateCoroutine = module->getFunction(
              candidate->getName().str() + kCoroutineSuffix);
          if (candidateCoroutine == nullptr ||
              candidateCoroutine->isDeclaration()) {
            ready = false;
            break;
          }
        }
        if (ready) {
          indirectCalls.push_back(call);
        } else if (!candidates.empty()) {
          boundedSites.push_back(
              {&function, "indirect callee is not transformed yet, call stays "
                          "bounded"});
        }
        continue;
      }
      if (!suspendableFunction.lookup(callee)) {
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
    for (CallInst *waitCall : waitCalls) {
      insertWaitSuspend(waitCall, handle, coroSave, coroSuspend, exitBlock);
    }
    for (CallInst *waitidCall : waitidCalls) {
      insertWaitidSuspend(waitidCall, handle, coroSave, coroSuspend, exitBlock);
    }
    for (CallInst *execCall : execCalls) {
      insertExecSuspend(execCall, kExecRequest, {execCall->getArgOperand(0)},
                        handle, coroSave, coroSuspend, exitBlock);
    }
    for (CallInst *execCall : execPathCalls) {
      insertExecSuspend(execCall, kExecPathRequest,
                        {execCall->getArgOperand(0), execCall->getArgOperand(1),
                         execCall->getArgOperand(2)},
                        handle, coroSave, coroSuspend, exitBlock);
    }
    for (CallInst *pipeCall : pipeCalls) {
      replaceWithKernelCall(pipeCall, kPipeRequest);
    }
    for (CallInst *pipeCall : pipe2Calls) {
      replaceWithKernelCall(pipeCall, kPipe2Request);
    }
    for (CallInst *signalCall : signalCalls) {
      replaceWithKernelCall(signalCall, kSignalRequest);
    }
    for (CallInst *killCall : killCalls) {
      replaceWithKernelCall(killCall, kKillRequest);
    }
    for (CallInst *raiseCall : raiseCalls) {
      replaceWithKernelCall(raiseCall, kRaiseRequest);
    }
    for (CallInst *sigactionCall : sigactionCalls) {
      replaceWithKernelCall(sigactionCall, kSigactionRequest);
    }
    for (CallInst *sigprocmaskCall : sigprocmaskCalls) {
      replaceWithKernelCall(sigprocmaskCall, kSigprocmaskRequest);
    }
    for (CallInst *sigpendingCall : sigpendingCalls) {
      replaceWithKernelCall(sigpendingCall, kSigpendingRequest);
    }
    for (CallInst *sigsuspendCall : sigsuspendCalls) {
      insertIoRequestSuspend(sigsuspendCall, kSigsuspendRequest,
                             kSigsuspendResult, handle, coroSave, coroSuspend,
                             exitBlock);
    }
    for (CallInst *sigwaitCall : sigwaitCalls) {
      insertSigwaitSuspend(sigwaitCall, 0, handle, coroSave, coroSuspend,
                           exitBlock);
    }
    for (CallInst *sigwaitinfoCall : sigwaitinfoCalls) {
      insertSigwaitSuspend(sigwaitinfoCall, 1, handle, coroSave, coroSuspend,
                           exitBlock);
    }
    for (CallInst *sigtimedwaitCall : sigtimedwaitCalls) {
      insertSigwaitSuspend(sigtimedwaitCall, 2, handle, coroSave, coroSuspend,
                           exitBlock);
    }
    for (CallInst *dup2Call : dup2Calls) {
      replaceWithKernelCall(dup2Call, kDup2Request);
    }
    for (CallInst *closeCall : closeCalls) {
      replaceWithKernelCall(closeCall, kCloseRequest);
    }
    for (CallInst *readCall : readCalls) {
      insertIoRequestSuspend(readCall, kReadRequest, kReadResult, handle,
                             coroSave, coroSuspend, exitBlock);
    }
    for (CallInst *writeCall : writeCalls) {
      insertIoRequestSuspend(writeCall, kWriteRequest, kWriteResult, handle,
                             coroSave, coroSuspend, exitBlock);
    }
    for (CallInst *pollCall : pollCalls) {
      insertIoRequestSuspend(pollCall, kPollRequest, kPollResult, handle,
                             coroSave, coroSuspend, exitBlock);
    }
    for (CallInst *selectCall : selectCalls) {
      insertIoRequestSuspend(selectCall, kSelectRequest, kSelectResult, handle,
                             coroSave, coroSuspend, exitBlock);
    }
    for (CallInst *fcntlCall : fcntlCalls) {
      replaceFcntlCall(fcntlCall);
    }
    for (CallInst *openCall : openCalls) {
      insertOpenSuspend(openCall, handle, coroSave, coroSuspend, exitBlock);
    }
    for (CallInst *lseekCall : lseekCalls) {
      replaceWithKernelCall(lseekCall, kLseekRequest);
    }
    for (CallInst *unlinkCall : unlinkCalls) {
      insertUnlinkSuspend(unlinkCall, handle, coroSave, coroSuspend, exitBlock);
    }
    for (CallInst *exitCall : exitCalls) {
      insertExitSuspend(exitCall, handle, promiseType, coroPromise, coroSave,
                        coroSuspend, exitBlock);
    }
    // A registration does not suspend, so the call is replaced in place and the
    // statements after it keep running.
    for (CallInst *atexitCall : atexitCalls) {
      replaceWithKernelCall(atexitCall, kAtexitRequest);
    }
    for (CallInst *atexitCall : cxaAtexitCalls) {
      replaceWithKernelCall(atexitCall, kCxaAtexitRequest);
    }
    for (CallInst *markerCall : markerCalls) {
      insertMarkerSuspend(markerCall, handle, coroSave, coroSuspend, exitBlock);
    }
    for (CallInst *calleeCall : calleeCalls) {
      insertCalleeTrampoline(calleeCall, coroutine, handle, promiseType,
                             coroSave, coroSuspend, coroPromise, exitBlock);
    }
    for (CallInst *indirectCall : indirectCalls) {
      insertIndirectDispatch(indirectCall, coroutine, handle, promiseType,
                             coroSave, coroSuspend, coroPromise, exitBlock);
    }

    Value *resultSlot = nullptr;
    if (indirectResult) {
      resultSlot = coroutine->getArg(coroutine->arg_size() - 1);
    }
    if (!lowerReturns(coroutine, handle, exitBlock, promiseType, coroPromise,
                      originalType->getReturnType(), resultSlot)) {
      return false;
    }

    // CoroSplit driven by the module to post order adaptor skips an internal
    // coroutine that has no uses, so the split needs a temporary reference.
    GlobalVariable *keepAlive =
        new GlobalVariable(*module, pointerType, false,
                           GlobalValue::InternalLinkage, coroutine,
                           "forkable.split.keep." + baseName);
    runCoroutinePipeline();
    keepAlive->eraseFromParent();

    if (!addDriver(function, coroutine)) {
      return false;
    }
    transformedFunctions.push_back(&function);
    errs() << "[forkable-coro] prepared " << baseName << "\n";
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

  // An exec never returns to the caller. The frame parks, the kernel either
  // replaces the whole image with the pristine one or hands the turn to a
  // second instance, and the new program starts elsewhere. The continuation
  // below is unreachable and keeps a placeholder value.
  void insertExecSuspend(CallInst *execCall, StringRef requestName,
                         ArrayRef<Value *> arguments, Value *handle,
                         Function *coroSave, Function *coroSuspend,
                         BasicBlock *exitBlock) {
    LLVMContext &context = module->getContext();
    BasicBlock *block = execCall->getParent();
    BasicBlock *continuation = block->splitBasicBlock(execCall, "exec.entry");
    block->getTerminator()->eraseFromParent();

    IRBuilder<> builder(block);
    SmallVector<Type *, 4> argumentTypes;
    for (Value *argument : arguments) {
      argumentTypes.push_back(argument->getType());
    }
    FunctionType *requestType = FunctionType::get(
        Type::getVoidTy(context), argumentTypes, false);
    FunctionCallee request =
        module->getOrInsertFunction(requestName, requestType);
    builder.CreateCall(request, arguments);
    Value *saveToken = builder.CreateCall(coroSave, {handle});
    Value *state = builder.CreateCall(coroSuspend, {saveToken, builder.getFalse()});
    SwitchInst *suspendSwitch = builder.CreateSwitch(state, exitBlock, 2);
    suspendSwitch->addCase(builder.getInt8(0), continuation);
    suspendSwitch->addCase(builder.getInt8(1), exitBlock);

    Value *placeholder = ConstantInt::get(execCall->getType(), -1);
    execCall->replaceAllUsesWith(placeholder);
    execCall->eraseFromParent();
  }

  // pipe, dup2 and close only change the kernel descriptor table, so the call
  // can be retargeted without a suspend. The kernel writes through the pointer
  // while this process image is active.
  // A sigreturn call is only a request to keep the mask the handler wrote, so it
  // needs no frame and no suspend. The walk covers every definition, because the
  // handler that makes the call is usually not a coroutine.
  void lowerSigreturnCalls(Module &module) {
    SmallVector<CallInst *, 8> calls;
    for (Function &function : module) {
      if (function.isDeclaration()) {
        continue;
      }
      for (Instruction &instruction : instructions(function)) {
        auto *call = dyn_cast<CallInst>(&instruction);
        if (call != nullptr && isSigreturnCall(call)) {
          calls.push_back(call);
        }
      }
    }
    for (CallInst *call : calls) {
      replaceWithKernelCall(call, kSigreturnRequest);
    }
  }

  // The group and session calls only read or write the process entry, so they
  // need no frame. The names share the shape of the calls they replace, so the
  // same module wide walk can hand each one its kernel name.
  static StringRef kernelGroupName(StringRef name) {
    if (name == "getpgrp") {
      return "microkernel_getpgrp";
    }
    if (name == "getpgid") {
      return "microkernel_getpgid";
    }
    if (name == "setpgid") {
      return "microkernel_setpgid";
    }
    if (name == "getsid") {
      return "microkernel_getsid";
    }
    if (name == "setsid") {
      return "microkernel_setsid";
    }
    return StringRef();
  }

  void lowerGroupCalls(Module &module) {
    SmallVector<std::pair<CallInst *, StringRef>, 8> calls;
    for (Function &function : module) {
      if (function.isDeclaration()) {
        continue;
      }
      for (Instruction &instruction : instructions(function)) {
        auto *call = dyn_cast<CallInst>(&instruction);
        if (call == nullptr || call->getCalledFunction() == nullptr) {
          continue;
        }
        StringRef kernelName =
            kernelGroupName(call->getCalledFunction()->getName());
        if (!kernelName.empty()) {
          calls.push_back({call, kernelName});
        }
      }
    }
    for (auto &entry : calls) {
      replaceWithKernelCall(entry.first, entry.second);
    }
  }

  void replaceWithKernelCall(CallInst *call, StringRef name) {
    IRBuilder<> builder(call);
    SmallVector<Value *, 4> arguments(call->args());
    FunctionCallee replacement =
        module->getOrInsertFunction(name, call->getFunctionType());
    CallInst *kernelCall = builder.CreateCall(replacement, arguments);
    kernelCall->setCallingConv(call->getCallingConv());
    call->replaceAllUsesWith(kernelCall);
    call->eraseFromParent();
  }

  // fcntl is variadic, so the kernel call is built with a fixed three argument
  // signature. The two argument form passes a zero third argument.
  void replaceFcntlCall(CallInst *call) {
    LLVMContext &context = module->getContext();
    Type *int32Type = Type::getInt32Ty(context);
    IRBuilder<> builder(call);
    Value *descriptor = call->getArgOperand(0);
    Value *command = call->getArgOperand(1);
    Value *argument = call->arg_size() > 2 ? call->getArgOperand(2)
                                          : ConstantInt::get(int32Type, 0);
    FunctionType *requestType =
        FunctionType::get(int32Type, {int32Type, int32Type, int32Type}, false);
    FunctionCallee replacement =
        module->getOrInsertFunction(kFcntlRequest, requestType);
    CallInst *kernelCall =
        builder.CreateCall(replacement, {descriptor, command, argument});
    call->replaceAllUsesWith(kernelCall);
    call->eraseFromParent();
  }

  // open has the same shape as fcntl, a fixed three argument call. The two
  // argument form passes a zero mode. The name is resolved by the kernel, which
  // may ask the host for it, so the call parks the frame and the descriptor is
  // read back after the resume.
  void insertOpenSuspend(CallInst *call, Value *handle, Function *coroSave,
                         Function *coroSuspend, BasicBlock *exitBlock) {
    LLVMContext &context = module->getContext();
    Type *int32Type = Type::getInt32Ty(context);
    BasicBlock *block = call->getParent();
    BasicBlock *continuation = block->splitBasicBlock(call, "open.resume");
    block->getTerminator()->eraseFromParent();

    IRBuilder<> builder(block);
    Value *path = call->getArgOperand(0);
    Value *flags = call->getArgOperand(1);
    Value *permission = call->arg_size() > 2
                            ? call->getArgOperand(2)
                            : ConstantInt::get(int32Type, 0);
    FunctionType *requestType = FunctionType::get(
        Type::getVoidTy(context), {path->getType(), int32Type, int32Type}, false);
    FunctionCallee request =
        module->getOrInsertFunction(kOpenRequest, requestType);
    builder.CreateCall(request, {path, flags, permission});
    Value *saveToken = builder.CreateCall(coroSave, {handle});
    Value *state = builder.CreateCall(coroSuspend, {saveToken, builder.getFalse()});
    SwitchInst *suspendSwitch = builder.CreateSwitch(state, exitBlock, 2);
    suspendSwitch->addCase(builder.getInt8(0), continuation);
    suspendSwitch->addCase(builder.getInt8(1), exitBlock);

    IRBuilder<> continuationBuilder(call);
    FunctionCallee result = module->getOrInsertFunction(kOpenResult, int32Type);
    Value *descriptor = continuationBuilder.CreateCall(result, {});
    call->replaceAllUsesWith(descriptor);
    call->eraseFromParent();
  }

  // unlink drops a name that may live in another instance, so it parks the
  // frame like open and reports the kernel result after the resume.
  void insertUnlinkSuspend(CallInst *call, Value *handle, Function *coroSave,
                           Function *coroSuspend, BasicBlock *exitBlock) {
    LLVMContext &context = module->getContext();
    Type *int32Type = Type::getInt32Ty(context);
    BasicBlock *block = call->getParent();
    BasicBlock *continuation = block->splitBasicBlock(call, "unlink.resume");
    block->getTerminator()->eraseFromParent();

    IRBuilder<> builder(block);
    Value *path = call->getArgOperand(0);
    FunctionType *requestType =
        FunctionType::get(Type::getVoidTy(context), {path->getType()}, false);
    FunctionCallee request =
        module->getOrInsertFunction(kUnlinkRequest, requestType);
    builder.CreateCall(request, {path});
    Value *saveToken = builder.CreateCall(coroSave, {handle});
    Value *state = builder.CreateCall(coroSuspend, {saveToken, builder.getFalse()});
    SwitchInst *suspendSwitch = builder.CreateSwitch(state, exitBlock, 2);
    suspendSwitch->addCase(builder.getInt8(0), continuation);
    suspendSwitch->addCase(builder.getInt8(1), exitBlock);

    IRBuilder<> continuationBuilder(call);
    FunctionCallee result = module->getOrInsertFunction(kUnlinkResult, int32Type);
    Value *answer = continuationBuilder.CreateCall(result, {});
    call->replaceAllUsesWith(answer);
    call->eraseFromParent();
  }

  // exit and _exit never return. The kernel records the code, flushes the
  // stdio streams when the flag says the call was `exit`, and ends the calling
  // process before the park. The scheduler never resumes a frame of a process
  // that has exited, so nothing after the call runs. The block below the call
  // is left unreferenced; it holds the compiler's unreachable marker or, in a
  // function that continues after a non returning branch, dead code.
  void insertExitSuspend(CallInst *exitCall, Value *handle,
                         StructType *promiseType, Function *coroPromise,
                         Function *coroSave, Function *coroSuspend,
                         BasicBlock *exitBlock) {
    LLVMContext &context = module->getContext();
    Type *int32Type = Type::getInt32Ty(context);
    BasicBlock *block = exitCall->getParent();
    block->splitBasicBlock(exitCall, "exit.dead");
    block->getTerminator()->eraseFromParent();

    IRBuilder<> builder(block);
    Value *code = exitCall->getArgOperand(0);
    Value *flush =
        ConstantInt::get(int32Type, isFlushingExitCall(exitCall) ? 1 : 0);
    FunctionCallee request = module->getOrInsertFunction(
        kExitRequest,
        FunctionType::get(Type::getVoidTy(context), {int32Type, int32Type},
                          false));
    builder.CreateCall(request, {code, flush});
    exitCall->eraseFromParent();
    // The marker is what tells the driver this frame will never come back. It
    // is stored before the park, so a driver that reads it after the frame
    // suspended sees the end without resuming the frame again. The code goes in
    // the result cell beside it, because a caller that stops on the marker has
    // no value of its own and hands this code up instead of an empty cell.
    Value *promise = builder.CreateCall(
        coroPromise, {handle, builder.getInt32(kPromiseAlignment),
                      builder.getFalse()});
    Value *packedCode = packResult(builder, code);
    if (packedCode != nullptr) {
      storePackedResult(builder, promiseType, promise, packedCode);
    }
    builder.CreateStore(
        builder.getInt32(1),
        builder.CreateStructGEP(promiseType, promise, kEndedField));
    Value *saveToken = builder.CreateCall(coroSave, {handle});
    Value *state = builder.CreateCall(coroSuspend, {saveToken, builder.getFalse()});
    // Both states return through the shared cleanup block, so a resume that
    // should never happen still stays parked instead of falling through.
    SwitchInst *suspendSwitch = builder.CreateSwitch(state, exitBlock, 2);
    suspendSwitch->addCase(builder.getInt8(0), exitBlock);
    suspendSwitch->addCase(builder.getInt8(1), exitBlock);
  }

  // read and write may block, so they park the frame and read the byte count
  // from the kernel after the resume.
  void insertIoRequestSuspend(CallInst *ioCall, StringRef requestName,
                              StringRef resultName, Value *handle,
                              Function *coroSave, Function *coroSuspend,
                              BasicBlock *exitBlock) {
    LLVMContext &context = module->getContext();
    Type *int32Type = Type::getInt32Ty(context);
    BasicBlock *block = ioCall->getParent();
    BasicBlock *continuation = block->splitBasicBlock(ioCall, "io.resume");
    block->getTerminator()->eraseFromParent();

    IRBuilder<> builder(block);
    SmallVector<Type *, 4> argumentTypes;
    SmallVector<Value *, 4> arguments(ioCall->args());
    for (Value *argument : arguments) {
      argumentTypes.push_back(argument->getType());
    }
    FunctionType *requestType = FunctionType::get(
        Type::getVoidTy(context), argumentTypes, false);
    FunctionCallee request =
        module->getOrInsertFunction(requestName, requestType);
    builder.CreateCall(request, arguments);
    Value *saveToken = builder.CreateCall(coroSave, {handle});
    Value *state = builder.CreateCall(coroSuspend, {saveToken, builder.getFalse()});
    SwitchInst *suspendSwitch = builder.CreateSwitch(state, exitBlock, 2);
    suspendSwitch->addCase(builder.getInt8(0), continuation);
    suspendSwitch->addCase(builder.getInt8(1), exitBlock);

    IRBuilder<> continuationBuilder(ioCall);
    FunctionCallee result = module->getOrInsertFunction(resultName, int32Type);
    Value *byteCount = continuationBuilder.CreateCall(result, {});
    ioCall->replaceAllUsesWith(byteCount);
    ioCall->eraseFromParent();
  }

  // sigwait, sigwaitinfo and sigtimedwait park the frame and read the kernel
  // result after the resume. The set stays in the caller image, and the kernel
  // writes the number or the siginfo_t there, so the request carries both
  // pointers, the timeout pointer when the call has one, and a flag that names
  // which call asked. `sigwait` reports zero and stores the number,
  // `sigwaitinfo` and `sigtimedwait` report the number and fill the structure.
  void insertSigwaitSuspend(CallInst *call, int kind, Value *handle,
                            Function *coroSave, Function *coroSuspend,
                            BasicBlock *exitBlock) {
    LLVMContext &context = module->getContext();
    Type *int32Type = Type::getInt32Ty(context);
    Type *pointerType = PointerType::get(context, 0);
    BasicBlock *block = call->getParent();
    BasicBlock *continuation =
        block->splitBasicBlock(call, "sigwait.resume");
    block->getTerminator()->eraseFromParent();

    IRBuilder<> builder(block);
    Value *set = call->getArgOperand(0);
    Value *number = kind == 0 ? call->getArgOperand(1)
                              : ConstantPointerNull::get(
                                    cast<PointerType>(pointerType));
    Value *info = kind != 0
                      ? call->getArgOperand(1)
                      : ConstantPointerNull::get(cast<PointerType>(pointerType));
    Value *timeout =
        kind == 2 ? call->getArgOperand(2)
                  : ConstantPointerNull::get(cast<PointerType>(pointerType));
    FunctionType *requestType =
        FunctionType::get(Type::getVoidTy(context),
                          {pointerType, pointerType, pointerType, pointerType,
                           int32Type},
                          false);
    FunctionCallee request =
        module->getOrInsertFunction(kSigwaitRequest, requestType);
    builder.CreateCall(request, {set, number, info, timeout,
                                 ConstantInt::get(int32Type, kind)});
    Value *saveToken = builder.CreateCall(coroSave, {handle});
    Value *state = builder.CreateCall(coroSuspend, {saveToken, builder.getFalse()});
    SwitchInst *suspendSwitch = builder.CreateSwitch(state, exitBlock, 2);
    suspendSwitch->addCase(builder.getInt8(0), continuation);
    suspendSwitch->addCase(builder.getInt8(1), exitBlock);

    IRBuilder<> continuationBuilder(call);
    FunctionCallee result =
        module->getOrInsertFunction(kSigwaitResult, int32Type);
    Value *answer = continuationBuilder.CreateCall(result, {});
    call->replaceAllUsesWith(answer);
    call->eraseFromParent();
  }

  void insertWaitSuspend(CallInst *waitCall, Value *handle,
                         Function *coroSave, Function *coroSuspend,
                         BasicBlock *exitBlock) {
    LLVMContext &context = module->getContext();
    BasicBlock *block = waitCall->getParent();
    BasicBlock *continuation = block->splitBasicBlock(waitCall, "wait.resume");
    block->getTerminator()->eraseFromParent();

    IRBuilder<> builder(block);
    Type *int32Type = Type::getInt32Ty(context);
    Type *pointerType = PointerType::get(context, 0);
    Value *target;
    Value *statusPointer;
    Value *options;
    if (waitCall->arg_size() == 3) {
      target = waitCall->getArgOperand(0);
      statusPointer = waitCall->getArgOperand(1);
      options = waitCall->getArgOperand(2);
    } else {
      target = ConstantInt::get(int32Type, -1);
      statusPointer = waitCall->getArgOperand(0);
      options = ConstantInt::get(int32Type, 0);
    }
    FunctionCallee request =
        module->getOrInsertFunction(kWaitRequest, Type::getVoidTy(context),
                                    int32Type, pointerType, int32Type);
    builder.CreateCall(request, {target, statusPointer, options});
    Value *saveToken = builder.CreateCall(coroSave, {handle});
    Value *state = builder.CreateCall(coroSuspend, {saveToken, builder.getFalse()});
    SwitchInst *suspendSwitch = builder.CreateSwitch(state, exitBlock, 2);
    suspendSwitch->addCase(builder.getInt8(0), continuation);
    suspendSwitch->addCase(builder.getInt8(1), exitBlock);

    IRBuilder<> continuationBuilder(waitCall);
    FunctionCallee waitResult =
        module->getOrInsertFunction(kWaitResult, waitCall->getType());
    Value *pid = continuationBuilder.CreateCall(waitResult, {});
    FunctionCallee waitStatus = module->getOrInsertFunction(
        kWaitStatus, Type::getVoidTy(context), pointerType);
    continuationBuilder.CreateCall(waitStatus, {statusPointer});
    waitCall->replaceAllUsesWith(pid);
    waitCall->eraseFromParent();
  }

  // waitid parks like waitpid and reports through the structure pointer the
  // caller passed. The kernel answers with the child pid it found, and the
  // completion writes the siginfo_t while the caller image is active. A call
  // that found nothing reports zero, and a failure reports minus one, so the
  // pid decides which of the two the call returns.
  void insertWaitidSuspend(CallInst *call, Value *handle, Function *coroSave,
                           Function *coroSuspend, BasicBlock *exitBlock) {
    LLVMContext &context = module->getContext();
    Type *int32Type = Type::getInt32Ty(context);
    Type *pointerType = PointerType::get(context, 0);
    BasicBlock *block = call->getParent();
    BasicBlock *continuation = block->splitBasicBlock(call, "waitid.resume");
    block->getTerminator()->eraseFromParent();

    IRBuilder<> builder(block);
    FunctionCallee request =
        module->getOrInsertFunction(kWaitidRequest, Type::getVoidTy(context),
                                    int32Type, int32Type, pointerType, int32Type);
    builder.CreateCall(request,
                       {call->getArgOperand(0), call->getArgOperand(1),
                        call->getArgOperand(2), call->getArgOperand(3)});
    Value *saveToken = builder.CreateCall(coroSave, {handle});
    Value *state = builder.CreateCall(coroSuspend, {saveToken, builder.getFalse()});
    SwitchInst *suspendSwitch = builder.CreateSwitch(state, exitBlock, 2);
    suspendSwitch->addCase(builder.getInt8(0), continuation);
    suspendSwitch->addCase(builder.getInt8(1), exitBlock);

    IRBuilder<> continuationBuilder(call);
    FunctionCallee waitResult =
        module->getOrInsertFunction(kWaitResult, int32Type);
    Value *pid = continuationBuilder.CreateCall(waitResult, {});
    FunctionCallee fillInfo =
        module->getOrInsertFunction(kWaitInfo, Type::getVoidTy(context),
                                    pointerType);
    continuationBuilder.CreateCall(fillInfo, {call->getArgOperand(2)});
    Value *failed = continuationBuilder.CreateICmpSLT(
        pid, ConstantInt::get(int32Type, 0));
    Value *answer = continuationBuilder.CreateSelect(
        failed, ConstantInt::get(int32Type, -1),
        ConstantInt::get(int32Type, 0));
    call->replaceAllUsesWith(answer);
    call->eraseFromParent();
  }

  void insertCalleeTrampoline(CallInst *call, Function *coroutine,
                              Value *handle, StructType *promiseType,
                              Function *coroSave, Function *coroSuspend,
                              Function *coroPromise, BasicBlock *exitBlock) {
    LLVMContext &context = module->getContext();
    Type *pointerType = PointerType::get(context, 0);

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
    Value *resultSlot = nullptr;
    if (isIndirectReturnType(call->getType())) {
      resultSlot = createResultSlot(coroutine, call->getType(), "child.result");
      arguments.push_back(resultSlot);
    }

    IRBuilder<> builder(site);
    Value *childHandle = builder.CreateCall(calleeCoroutine, arguments);
    // The child handle lives in the promise, not in an anonymous spill slot,
    // so a relocation pass can find the pointer by a known offset.
    Value *selfPromise = builder.CreateCall(
        coroPromise,
        {handle, builder.getInt32(kPromiseAlignment), builder.getFalse()});
    builder.CreateStore(
        childHandle,
        builder.CreateStructGEP(promiseType, selfPromise, kChildField));
    Value *saveToken = builder.CreateCall(coroSave, {handle});
    Value *state = builder.CreateCall(coroSuspend, {saveToken, builder.getFalse()});
    SwitchInst *suspendSwitch = builder.CreateSwitch(state, exitBlock, 2);
    suspendSwitch->addCase(builder.getInt8(0), rest);
    suspendSwitch->addCase(builder.getInt8(1), exitBlock);

    // The scheduler, not this frame, resumes the child. By the time control
    // returns here the child has reported done, so the result is final. The
    // slot is cleared so the next park is not mistaken for a child call.
    //
    // A child that ended through exit reports it in the end marker of its own
    // promise and never writes a result. The caller has to stop at the call
    // site too, because a real call never comes back, and the statements after
    // it would otherwise read a cell the child never wrote. The kernel path
    // ends the process before the caller is resumed, so this branch is what
    // makes a direct driver call of an exit helper behave like a real call.
    Type *int32Type = Type::getInt32Ty(context);
    Constant *nullPointer =
        ConstantPointerNull::get(cast<PointerType>(pointerType));
    FunctionCallee endedFunction = module->getOrInsertFunction(
        kFrameEnded, FunctionType::get(int32Type, {pointerType}, false));

    IRBuilder<> restBuilder(rest);
    restBuilder.SetInsertPoint(rest, rest->begin());
    Value *resumePromise = restBuilder.CreateCall(
        coroPromise, {handle, restBuilder.getInt32(kPromiseAlignment),
                      restBuilder.getFalse()});
    Value *childSlot =
        restBuilder.CreateStructGEP(promiseType, resumePromise, kChildField);
    Value *child = restBuilder.CreateLoad(pointerType, childSlot);
    restBuilder.CreateStore(nullPointer, childSlot);
    Value *hasChild = restBuilder.CreateICmpNE(child, nullPointer);
    Instruction *firstContinuation = &*restBuilder.GetInsertPoint();
    BasicBlock *continuation =
        rest->splitBasicBlock(firstContinuation, "child.value");
    rest->getTerminator()->eraseFromParent();
    BasicBlock *check = BasicBlock::Create(context, "child.check", coroutine);
    BasicBlock *endedBlock =
        BasicBlock::Create(context, "child.ended", coroutine);
    IRBuilder<> branchBuilder(rest);
    branchBuilder.SetInsertPoint(rest, rest->end());
    branchBuilder.CreateCondBr(hasChild, check, continuation);

    IRBuilder<> checkBuilder(check);
    Value *endedValue = checkBuilder.CreateCall(endedFunction, {child});
    Value *isEnded = checkBuilder.CreateICmpNE(endedValue,
                                               checkBuilder.getInt32(0));
    // The ended child wrote the code it asked for into its own result cell, so
    // the caller can hand that code up instead of a cell nobody wrote.
    Value *childPromise = checkBuilder.CreateCall(
        coroPromise, {child, checkBuilder.getInt32(kPromiseAlignment),
                      checkBuilder.getFalse()});
    Value *childPacked =
        loadPackedResult(checkBuilder, promiseType, childPromise);
    checkBuilder.CreateCondBr(isEnded, endedBlock, continuation);

    IRBuilder<> endedBuilder(endedBlock);
    Value *endedPromise = endedBuilder.CreateCall(
        coroPromise, {handle, endedBuilder.getInt32(kPromiseAlignment),
                      endedBuilder.getFalse()});
    // The caller never returns a value of its own once the child ended, so the
    // code travels in the caller cell and a chain of callers hands the same
    // code up to the C caller of the outermost driver.
    storePackedResult(endedBuilder, promiseType, endedPromise, childPacked);
    endedBuilder.CreateStore(
        endedBuilder.getInt32(1),
        endedBuilder.CreateStructGEP(promiseType, endedPromise, kEndedField));
    endedBuilder.CreateBr(exitBlock);

    IRBuilder<> valueBuilder(continuation);
    valueBuilder.SetInsertPoint(continuation, continuation->begin());
    // The check block does not dominate this one, so the promise is asked for
    // again here rather than carried across the branch.
    Value *valuePromise = valueBuilder.CreateCall(
        coroPromise, {child, valueBuilder.getInt32(kPromiseAlignment),
                      valueBuilder.getFalse()});
    Value *packed = loadPackedResult(valueBuilder, promiseType, valuePromise);

    // A void callee has no value to hand back, and the call site continues
    // without a replacement. A callee whose value does not fit the result cell
    // wrote it into the buffer this frame owns, and the load keeps the type the
    // call site expects.
    if (!call->getType()->isVoidTy()) {
      Value *result = resultSlot != nullptr
                          ? valueBuilder.CreateLoad(call->getType(), resultSlot)
                          : unpackResult(valueBuilder, packed, call->getType());
      if (result == nullptr) {
        return;
      }
      call->replaceAllUsesWith(result);
    }
    call->eraseFromParent();
  }

  // A call through a pointer has no single callee, so the site becomes a small
  // dispatch. Each candidate the pointer can hold gets a trampoline that starts
  // that candidate's coroutine, stores the child handle in the caller promise
  // and parks the caller. A pointer outside the set falls through to the
  // original indirect call, which keeps normal call semantics. The kernel then
  // sees the child frame like any other and schedules it, so a fork inside the
  // indirect callee runs in both processes instead of only the child.
  void insertIndirectDispatch(CallInst *call, Function *coroutine, Value *handle,
                              StructType *promiseType, Function *coroSave,
                              Function *coroSuspend, Function *coroPromise,
                              BasicBlock *exitBlock) {
    LLVMContext &context = module->getContext();
    Type *pointerType = PointerType::get(context, 0);
    Type *int32Type = Type::getInt32Ty(context);
    Constant *nullPointer =
        ConstantPointerNull::get(cast<PointerType>(pointerType));

    SmallVector<Function *, 4> candidates;
    collectIndirectCandidates(call, candidates);
    SmallVector<Function *, 4> dispatchable;
    for (Function *candidate : candidates) {
      Function *candidateCoroutine = module->getFunction(
          candidate->getName().str() + kCoroutineSuffix);
      if (candidateCoroutine != nullptr && !candidateCoroutine->isDeclaration()) {
        dispatchable.push_back(candidate);
      }
    }
    if (dispatchable.empty()) {
      return;
    }

    SmallVector<Value *, 4> arguments;
    for (Value *argument : call->args()) {
      arguments.push_back(argument);
    }
    Value *resultSlot = nullptr;
    if (isIndirectReturnType(call->getType())) {
      resultSlot =
          createResultSlot(coroutine, call->getType(), "indirect.result");
    }

    BasicBlock *block = call->getParent();
    BasicBlock *fallback = block->splitBasicBlock(call, "indirect.site");
    BasicBlock *afterCall =
        fallback->splitBasicBlock(std::next(call->getIterator()), "indirect.after");
    BasicBlock *dispatch =
        BasicBlock::Create(context, "indirect.dispatch", coroutine, fallback);
    block->getTerminator()->eraseFromParent();
    IRBuilder<> entryBuilder(block);
    entryBuilder.CreateBr(dispatch);

    Function *endedFunction = module->getFunction(kFrameEnded);
    if (endedFunction == nullptr) {
      endedFunction = Function::Create(
          FunctionType::get(int32Type, {pointerType}, false),
          GlobalValue::ExternalLinkage, kFrameEnded, module);
    }

    SmallVector<BasicBlock *, 4> trampolines;
    for (Function *candidate : dispatchable) {
      trampolines.push_back(BasicBlock::Create(
          context, ("indirect." + candidate->getName()).str(), coroutine));
    }
    BasicBlock *resume =
        BasicBlock::Create(context, "child.resume", coroutine);
    BasicBlock *check = BasicBlock::Create(context, "child.check", coroutine);
    BasicBlock *value = BasicBlock::Create(context, "child.value", coroutine);
    BasicBlock *endedBlock =
        BasicBlock::Create(context, "child.ended", coroutine);

    SmallVector<BasicBlock *, 4> checks;
    checks.push_back(dispatch);
    for (unsigned index = 1; index < dispatchable.size(); ++index) {
      checks.push_back(
          BasicBlock::Create(context, "indirect.check", coroutine));
    }
    Value *target = call->getCalledOperand();
    for (unsigned index = 0; index < dispatchable.size(); ++index) {
      BasicBlock *miss =
          index + 1 < dispatchable.size() ? checks[index + 1] : fallback;
      Constant *candidatePointer = dispatchable[index];
      if (candidatePointer->getType() != target->getType()) {
        candidatePointer =
            ConstantExpr::getBitCast(candidatePointer, target->getType());
      }
      IRBuilder<> checkBuilder(checks[index]);
      Value *matches = checkBuilder.CreateICmpEQ(target, candidatePointer);
      checkBuilder.CreateCondBr(matches, trampolines[index], miss);
    }

    // Every trampoline ends in the same suspend, because the resume point is
    // the caller frame and the child slot names which candidate was started.
    for (unsigned index = 0; index < dispatchable.size(); ++index) {
      Function *candidateCoroutine = module->getFunction(
          dispatchable[index]->getName().str() + kCoroutineSuffix);
      IRBuilder<> trampolineBuilder(trampolines[index]);
      SmallVector<Value *, 4> trampolineArguments(arguments);
      if (resultSlot != nullptr) {
        trampolineArguments.push_back(resultSlot);
      }
      Value *childHandle =
          trampolineBuilder.CreateCall(candidateCoroutine, trampolineArguments);
      Value *selfPromise = trampolineBuilder.CreateCall(
          coroPromise,
          {handle, trampolineBuilder.getInt32(kPromiseAlignment),
           trampolineBuilder.getFalse()});
      trampolineBuilder.CreateStore(
          childHandle,
          trampolineBuilder.CreateStructGEP(promiseType, selfPromise,
                                            kChildField));
      Value *saveToken = trampolineBuilder.CreateCall(coroSave, {handle});
      Value *state =
          trampolineBuilder.CreateCall(coroSuspend, {saveToken,
                                                     trampolineBuilder.getFalse()});
      SwitchInst *suspendSwitch =
          trampolineBuilder.CreateSwitch(state, exitBlock, 2);
      suspendSwitch->addCase(trampolineBuilder.getInt8(0), resume);
      suspendSwitch->addCase(trampolineBuilder.getInt8(1), exitBlock);
    }

    IRBuilder<> resumeBuilder(resume);
    Value *resumePromise = resumeBuilder.CreateCall(
        coroPromise,
        {handle, resumeBuilder.getInt32(kPromiseAlignment),
         resumeBuilder.getFalse()});
    Value *childSlot = resumeBuilder.CreateStructGEP(promiseType, resumePromise,
                                                     kChildField);
    Value *child = resumeBuilder.CreateLoad(pointerType, childSlot);
    resumeBuilder.CreateStore(nullPointer, childSlot);
    Value *hasChild = resumeBuilder.CreateICmpNE(child, nullPointer);
    resumeBuilder.CreateCondBr(hasChild, check, value);

    IRBuilder<> checkBuilder(check);
    Value *endedValue = checkBuilder.CreateCall(endedFunction, {child});
    Value *isEnded =
        checkBuilder.CreateICmpNE(endedValue, checkBuilder.getInt32(0));
    Value *childPromise = checkBuilder.CreateCall(
        coroPromise,
        {child, checkBuilder.getInt32(kPromiseAlignment),
         checkBuilder.getFalse()});
    Value *childPacked =
        loadPackedResult(checkBuilder, promiseType, childPromise);
    checkBuilder.CreateCondBr(isEnded, endedBlock, value);

    IRBuilder<> endedBuilder(endedBlock);
    Value *endedPromise = endedBuilder.CreateCall(
        coroPromise,
        {handle, endedBuilder.getInt32(kPromiseAlignment),
         endedBuilder.getFalse()});
    storePackedResult(endedBuilder, promiseType, endedPromise, childPacked);
    endedBuilder.CreateStore(
        endedBuilder.getInt32(1),
        endedBuilder.CreateStructGEP(promiseType, endedPromise, kEndedField));
    endedBuilder.CreateBr(exitBlock);

    IRBuilder<> valueBuilder(value);
    Value *valuePromise = valueBuilder.CreateCall(
        coroPromise,
        {child, valueBuilder.getInt32(kPromiseAlignment),
         valueBuilder.getFalse()});
    Value *packed = loadPackedResult(valueBuilder, promiseType, valuePromise);
    if (call->getType()->isVoidTy()) {
      valueBuilder.CreateBr(afterCall);
      return;
    }
    Value *result = resultSlot != nullptr
                        ? valueBuilder.CreateLoad(call->getType(), resultSlot)
                        : unpackResult(valueBuilder, packed, call->getType());
    if (result == nullptr) {
      valueBuilder.CreateBr(afterCall);
      return;
    }
    valueBuilder.CreateBr(afterCall);
    PHINode *resultPhi =
        PHINode::Create(call->getType(), 2, "indirect.result",
                        afterCall->begin());
    call->replaceAllUsesWith(resultPhi);
    resultPhi->addIncoming(result, value);
    resultPhi->addIncoming(call, fallback);
  }

  bool lowerReturns(Function *coroutine, Value *handle, BasicBlock *exitBlock,
                    StructType *promiseType, Function *coroPromise,
                    Type *returnType, Value *resultSlot) {
    LLVMContext &context = module->getContext();

    SmallVector<ReturnInst *, 8> returns;
    for (Instruction &instruction : instructions(*coroutine)) {
      auto *returnInst = dyn_cast<ReturnInst>(&instruction);
      if (returnInst == nullptr || returnInst->getParent() == exitBlock) {
        continue;
      }
      returns.push_back(returnInst);
    }
    if (returns.empty()) {
      // A body that ends in a noreturn call has no return instruction at all,
      // which is the shape of a helper that only calls exit. The frame reports
      // done never, and the kernel ends the process on the exit request, so
      // there is nothing to lower here.
      return true;
    }

    BasicBlock *returnBlock =
        BasicBlock::Create(context, "coro.return", coroutine);
    PHINode *resultPhi = nullptr;
    if (!returnType->isVoidTy()) {
      resultPhi = PHINode::Create(returnType, returns.size(),
                                  "forkable.result", returnBlock);
    }
    for (ReturnInst *returnInst : returns) {
      Value *value = returnInst->getReturnValue();
      if (returnType->isVoidTy()) {
        if (value != nullptr) {
          return false;
        }
      } else {
        if (value == nullptr || value->getType() != returnType) {
          return false;
        }
        resultPhi->addIncoming(value, returnInst->getParent());
      }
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
    if (resultPhi != nullptr) {
      if (resultSlot != nullptr) {
        // A type wider than the result cell is written where the caller put its
        // slot. A store of the aggregate needs no packing and keeps the struct
        // or vector layout the target ABI gave it.
        StoreInst *store = builder.CreateStore(resultPhi, resultSlot);
        store->setAlignment(module->getDataLayout().getABITypeAlign(returnType));
      } else {
        Value *packed = packResult(builder, resultPhi);
        if (packed == nullptr) {
          return false;
        }
        storePackedResult(builder, promiseType, promise, packed);
      }
    }
    builder.CreateBr(exitBlock);
    return true;
  }

  bool addDriver(Function &function, Function *coroutine) {
    LLVMContext &context = module->getContext();
    Type *pointerType = PointerType::get(context, 0);
    Type *int64Type = Type::getInt64Ty(context);
    Type *returnType = function.getReturnType();

    if (module->getFunction(coroutine->getName().str() + ".resume") == nullptr) {
      errs() << "[forkable-coro] missing resume for " << coroutine->getName()
             << "\n";
      return false;
    }

    BasicBlock *entry = BasicBlock::Create(context, "entry", &function);
    IRBuilder<> builder(entry);
    SmallVector<Value *, 4> arguments;
    for (Argument &argument : function.args()) {
      arguments.push_back(&argument);
    }
    Value *resultSlot = nullptr;
    if (isIndirectReturnType(returnType)) {
      resultSlot = createResultSlot(&function, returnType, "forkable.result");
      arguments.push_back(resultSlot);
    }
    Value *handle = builder.CreateCall(coroutine, arguments);
    FunctionCallee drive = module->getOrInsertFunction(
        kDriveHelper, int64Type, pointerType);
    Value *packed = builder.CreateCall(drive, {handle});
    if (returnType->isVoidTy()) {
      builder.CreateRetVoid();
    } else if (resultSlot != nullptr) {
      builder.CreateRet(builder.CreateLoad(returnType, resultSlot));
    } else {
      Value *result = unpackResult(builder, packed, returnType);
      if (result == nullptr) {
        return false;
      }
      builder.CreateRet(result);
    }

    errs() << "[forkable-coro] driver " << function.getName() << "\n";
    return true;
  }

  template <typename Builder = PassBuilder>
  static PassBuilder makePassBuilder(LLVMContext &context, std::true_type) {
    return Builder(context);
  }

  template <typename Builder = PassBuilder>
  static PassBuilder makePassBuilder(LLVMContext &, std::false_type) {
    return Builder();
  }

  void runCoroutinePipeline() {
    LoopAnalysisManager loopAnalyses;
    FunctionAnalysisManager functionAnalyses;
    CGSCCAnalysisManager cgsccAnalyses;
    ModuleAnalysisManager moduleAnalyses;

    // The pipeline needs no target machine, and the two LLVM trees in use take
    // different first arguments, the target machine here and the context in the
    // tree the archive line builds. The constructor the headers provide is the
    // one the pass calls.
    PassBuilder passBuilder =
        makePassBuilder(module->getContext(),
                        std::is_constructible<PassBuilder, LLVMContext &>{});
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
    StructType *promiseType = getPromiseType(context);
    Function *coroPromise = getIntrinsic(Intrinsic::coro_promise);
    Function *coroResume = getIntrinsic(Intrinsic::coro_resume);

    Function *promiseFunction = module->getFunction("forkable_frame_promise");
    if (promiseFunction == nullptr) {
      promiseFunction = Function::Create(
          FunctionType::get(pointerType, {pointerType}, false),
          GlobalValue::ExternalLinkage, "forkable_frame_promise", module);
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

    Function *resumeFunction = module->getFunction("forkable_frame_resume");
    if (resumeFunction == nullptr) {
      resumeFunction = Function::Create(
          FunctionType::get(Type::getVoidTy(context), {pointerType}, false),
          GlobalValue::ExternalLinkage, "forkable_frame_resume", module);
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
    } accessors[] = {{"forkable_frame_done", 0},
                     {"forkable_frame_result", 1},
                     {kFrameEnded, kEndedField}};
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

    // The accessors above narrow to the low half on the way out, which is all
    // an i32 return needs and less than an i64 or a double return carries. This
    // one hands the whole packed word back, so the caller decides where the
    // narrowing happens.
    Type *int64Type = Type::getInt64Ty(context);
    Function *wideFunction = module->getFunction(kFrameResultWide);
    if (wideFunction == nullptr) {
      wideFunction = Function::Create(
          FunctionType::get(int64Type, {pointerType}, false),
          GlobalValue::ExternalLinkage, kFrameResultWide, module);
    }
    if (wideFunction->isDeclaration()) {
      wideFunction->getArg(0)->setName("frame");
      BasicBlock *entry = BasicBlock::Create(context, "entry", wideFunction);
      IRBuilder<> builder(entry);
      Value *promise =
          builder.CreateCall(promiseFunction, {wideFunction->getArg(0)});
      builder.CreateRet(loadPackedResult(builder, promiseType, promise));
    }

    Function *childFunction = module->getFunction("forkable_frame_child");
    if (childFunction == nullptr) {
      childFunction = Function::Create(
          FunctionType::get(pointerType, {pointerType}, false),
          GlobalValue::ExternalLinkage, "forkable_frame_child", module);
    }
    if (childFunction->isDeclaration()) {
      childFunction->getArg(0)->setName("frame");
      BasicBlock *entry = BasicBlock::Create(context, "entry", childFunction);
      IRBuilder<> builder(entry);
      Value *promise =
          builder.CreateCall(promiseFunction, {childFunction->getArg(0)});
      Value *slot = builder.CreateStructGEP(promiseType, promise, kChildField);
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
    Type *int64Type = Type::getInt64Ty(context);

    Function *drive = module->getFunction(kDriveHelper);
    if (drive == nullptr) {
      drive = Function::Create(
          FunctionType::get(int64Type, {pointerType}, false),
          GlobalValue::ExternalLinkage, kDriveHelper, module);
    }
    if (!drive->isDeclaration()) {
      return;
    }
    Function *doneFunction = module->getFunction("forkable_frame_done");
    Function *endedFunction = module->getFunction("forkable_frame_ended");
    Function *promiseFunction = module->getFunction("forkable_frame_promise");
    Function *childFunction = module->getFunction("forkable_frame_child");
    Function *resumeFunction = module->getFunction("forkable_frame_resume");
    if (doneFunction == nullptr || endedFunction == nullptr ||
        promiseFunction == nullptr || childFunction == nullptr ||
        resumeFunction == nullptr) {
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
    Value *ended = loopBuilder.CreateCall(endedFunction, {frame});
    // A frame that parked on the exit suspend has ended and will never store
    // done, so the marker is the second half of the stop condition. Watching
    // for a turn without progress is not enough, because a marker suspend that
    // parks the frame again also makes no progress and has to be resumed.
    Value *finished = loopBuilder.CreateOr(
        loopBuilder.CreateICmpNE(done, loopBuilder.getInt32(0)),
        loopBuilder.CreateICmpNE(ended, loopBuilder.getInt32(0)));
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
    Value *promise =
        finishBuilder.CreateCall(promiseFunction, {frame});
    Value *packed =
        loadPackedResult(finishBuilder, getPromiseType(context), promise);
    finishBuilder.CreateRet(packed);
  }

  // Every mutable global outside the kernel belongs to one process. The kernel
  // copies those bytes at a fork and at every image switch, so the linker
  // resolves their addresses into a descriptor table the kernel can walk.
  // Shared state is either constant, explicitly sectioned as microkernel_shared, or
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

    errs() << "[forkable-coro] " << tableName << " " << entries.size()
           << " regions\n";
  }

  void lowerRemainingIntrinsics() {
    LLVMContext &context = module->getContext();
    Type *pointerType = PointerType::get(context, 0);
    Type *int32Type = Type::getInt32Ty(context);
    Value *tokenNone = ConstantTokenNone::get(context);

    Function *anchor =
        Function::Create(FunctionType::get(pointerType, false),
                         GlobalValue::InternalLinkage, "forkable.lower.anchor",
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
        module->getOrInsertNamedMetadata("forkable.suspendable");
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
                                     "forkable_suspendable_table");
    ArrayType *flagType = ArrayType::get(int32Type, flagEntries.size());
    auto *flags = new GlobalVariable(*module, flagType, true,
                                     GlobalValue::ExternalLinkage,
                                     ConstantArray::get(flagType, flagEntries),
                                     "forkable_suspendable_flags");
    auto *count = new GlobalVariable(
        *module, int32Type, true, GlobalValue::ExternalLinkage,
        ConstantInt::get(int32Type, tableEntries.size()),
        "forkable_suspendable_count");

    addUsedGlobals({table, flags, count});

    errs() << "[forkable-coro] summary " << tableEntries.size()
           << " suspendable functions " << jsPiFunction.size()
           << " jspi functions\n";
  }
};

} // namespace

extern "C" __attribute__((visibility("default"))) PassPluginLibraryInfo
llvmGetPassPluginInfo() {
  return {LLVM_PLUGIN_API_VERSION, "ForkableCoroutinize", "0.2.0",
          [](PassBuilder &passBuilder) {
            passBuilder.registerPipelineParsingCallback(
                [](StringRef name, ModulePassManager &modulePassManager,
                   ArrayRef<PassBuilder::PipelineElement>) {
                  if (name == "forkable-coroutinize") {
                    modulePassManager.addPass(ForkableCoroutinizePass(false));
                    return true;
                  }
                  if (name == "forkable-coroutinize-bounded") {
                    modulePassManager.addPass(ForkableCoroutinizePass(true));
                    return true;
                  }
                  return false;
                });
          }};
}
