add_executable(xor-probe xor-probe.c)

em_x11_finalize_demo(xor-probe
    EXPORT_NAME createXorProbeModule
    LIBS X11
)

target_compile_options(xor-probe PRIVATE ${EM_X11_WARN_FLAGS})
