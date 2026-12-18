add_executable(glxgears-gl4es
    ${CMAKE_SOURCE_DIR}/ignored-area/third-party/glxgears/glxgears.c
)

# Upstream is -Wall clean on a real toolchain but our strict flags trip on
# a few patterns.
target_compile_options(glxgears-gl4es PRIVATE -w)

# Same client source as examples/glxgears, different GL supply: gl4es
# translates the fixed pipeline itself, so there is no
# LEGACY_GL_EMULATION, no display-list shim and no --wrap redirection.
# gl4es implements glNewList/glCallList/glCallList natively.
em_x11_finalize_demo(glxgears-gl4es
    EXPORT_NAME createGlxgearsGl4esModule
    LIBS X11 Xext
)

target_link_libraries(glxgears-gl4es PRIVATE GL4ES GLX4ES)

target_link_options(glxgears-gl4es PRIVATE
    "SHELL:-s FULL_ES2=1"
    "SHELL:-s MIN_WEBGL_VERSION=2"
    "SHELL:-s MAX_WEBGL_VERSION=2"
)
