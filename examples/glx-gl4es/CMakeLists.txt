add_executable(glx-gl4es glx-triangle.c)

# gl4es translates the fixed pipeline into GLES2; the GLX backend in
# libGLX4ES.a drives it. Both archives come before the port's archives so
# their glX* and gl* symbols win over libGLX.a and libGL's emulation.
em_x11_finalize_demo(glx-gl4es
    EXPORT_NAME createGlxGl4esModule
    LIBS X11 Xext
    EXTRA_FUNCTIONS _tick
    JSPI_EXPORTS tick
)

target_link_libraries(glx-gl4es PRIVATE GL4ES GLX4ES)

# gl4es only needs the GLES2 subset. FULL_ES2 asks Emscripten for the
# complete GLES2 binding table, which is what gl4es resolves through
# emscripten_GetProcAddress.
target_link_options(glx-gl4es PRIVATE
    "SHELL:-s FULL_ES2=1"
    "SHELL:-s MIN_WEBGL_VERSION=2"
    "SHELL:-s MAX_WEBGL_VERSION=2"
)

target_compile_options(glx-gl4es PRIVATE ${EM_X11_WARN_FLAGS})
