#include "llvm/IR/Function.h"
#include "llvm/IR/Module.h"
#include "llvm/Passes/PassBuilder.h"
#include "llvm/Plugins/PassPlugin.h"
#include "llvm/Support/raw_ostream.h"

using namespace llvm;

namespace {

struct HwjsProbePass : PassInfoMixin<HwjsProbePass> {
  PreservedAnalyses run(Module &module, ModuleAnalysisManager &) {
    errs() << "[hwjs-probe] module " << module.getModuleIdentifier()
           << " functions " << module.size() << "\n";
    for (Function &function : module) {
      errs() << "[hwjs-probe] " << (function.isDeclaration() ? "decl " : "def ")
             << function.getName() << "\n";
    }
    return PreservedAnalyses::all();
  }

  static bool isRequired() { return true; }
};

} // namespace

extern "C" __attribute__((visibility("default"))) PassPluginLibraryInfo
llvmGetPassPluginInfo() {
  return {LLVM_PLUGIN_API_VERSION, "HwjsProbe", "0.1.0",
          [](PassBuilder &passBuilder) {
            passBuilder.registerPipelineStartEPCallback(
                [](ModulePassManager &modulePassManager, OptimizationLevel) {
                  modulePassManager.addPass(HwjsProbePass());
                });
          }};
}
