#include "llvm/IR/Constants.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/PassManager.h"
#include "llvm/Passes/PassBuilder.h"
#include "llvm/Plugins/PassPlugin.h"
#include "llvm/Support/raw_ostream.h"

using namespace llvm;

namespace {

// Whole-module demo pass. It reports what the merged module contains and
// changes the observable return value of child_value from 7 to 42. The
// informational mixin has a different name in the two LLVM trees in use, so the
// pass carries the three members itself.
struct ForkableLinkPassMixin {
  static StringRef name() { return "ForkableRewritePass"; }

  void printPipeline(raw_ostream &stream,
                     function_ref<StringRef(StringRef)> mapClassName) {
    stream << mapClassName(name());
  }

  static bool isRequired() { return true; }
};

struct ForkableRewritePass : ForkableLinkPassMixin {
  PreservedAnalyses run(Module &module, ModuleAnalysisManager &) {
    errs() << "[forkable-link] module " << module.getModuleIdentifier()
           << " functions " << module.size() << "\n";
    for (Function &function : module) {
      errs() << "[forkable-link] " << (function.isDeclaration() ? "decl " : "def ")
             << function.getName() << "\n";
    }

    bool changed = false;
    for (Function &function : module) {
      if (function.isDeclaration() || function.getName() != "child_value") {
        continue;
      }
      for (BasicBlock &block : function) {
        auto *returnInst = dyn_cast<ReturnInst>(block.getTerminator());
        if (!returnInst) {
          continue;
        }
        Value *returnValue = returnInst->getReturnValue();
        if (!isa<ConstantInt>(returnValue)) {
          continue;
        }
        returnInst->setOperand(0, ConstantInt::get(returnValue->getType(), 42));
        changed = true;
      }
    }

    return changed ? PreservedAnalyses::none() : PreservedAnalyses::all();
  }

  static bool isRequired() { return true; }
};

} // namespace

extern "C" __attribute__((visibility("default"))) PassPluginLibraryInfo
llvmGetPassPluginInfo() {
  return {LLVM_PLUGIN_API_VERSION, "ForkableLinkRewrite", "0.1.0",
          [](PassBuilder &passBuilder) {
            passBuilder.registerPipelineParsingCallback(
                [](StringRef name, ModulePassManager &modulePassManager,
                   ArrayRef<PassBuilder::PipelineElement>) {
                  if (name != "forkable-rewrite") {
                    return false;
                  }
                  modulePassManager.addPass(ForkableRewritePass());
                  return true;
                });
          }};
}
