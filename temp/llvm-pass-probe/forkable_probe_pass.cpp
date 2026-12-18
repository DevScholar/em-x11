#include "llvm/IR/Function.h"
#include "llvm/IR/Module.h"
#include "llvm/Passes/PassBuilder.h"
#include "llvm/Plugins/PassPlugin.h"
#include "llvm/Support/raw_ostream.h"

using namespace llvm;

namespace {

struct ForkableProbePass : PassInfoMixin<ForkableProbePass> {
  PreservedAnalyses run(Module &module, ModuleAnalysisManager &) {
    errs() << "[forkable-probe] module " << module.getModuleIdentifier()
           << " functions " << module.size() << "\n";
    for (Function &function : module) {
      errs() << "[forkable-probe] " << (function.isDeclaration() ? "decl " : "def ")
             << function.getName() << "\n";
    }
    return PreservedAnalyses::all();
  }

  static bool isRequired() { return true; }
};

} // namespace

extern "C" __attribute__((visibility("default"))) PassPluginLibraryInfo
llvmGetPassPluginInfo() {
  return {LLVM_PLUGIN_API_VERSION, "ForkableProbe", "0.1.0",
          [](PassBuilder &passBuilder) {
            passBuilder.registerPipelineStartEPCallback(
                [](ModulePassManager &modulePassManager, OptimizationLevel) {
                  modulePassManager.addPass(ForkableProbePass());
                });
          }};
}
