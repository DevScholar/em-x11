typedef unsigned int uint32_t;

struct PassPluginLibraryInfo {
  uint32_t APIVersion;
  const char *PluginName;
  const char *PluginVersion;
  void (*RegisterPassBuilderCallbacks)(void *pass_builder);
};

static void register_callbacks(void *pass_builder) {
  (void)pass_builder;
  __builtin_printf("[forkable-probe] register callbacks called\n");
}

__attribute__((visibility("default")))
struct PassPluginLibraryInfo llvmGetPassPluginInfo(void) {
  __builtin_printf("[forkable-probe] llvmGetPassPluginInfo called\n");
  struct PassPluginLibraryInfo info = {2, "forkable-probe", "0.1.0", register_callbacks};
  return info;
}
