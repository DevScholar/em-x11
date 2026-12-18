# gl4es 17f0894e -- OpenGL 1.x/2.x to GLES2 translation layer.
#
# Built with NOX11 and NOEGL so it owns no window system and loads no
# driver: the embedder creates the GLES context and supplies the function
# lookup. em-x11's GLX backend (native/glx/glx_gl4es.c) does both.
#
# The upstream CMakeLists is not used. It assumes a host CMake with
# EGL/GBM probe support and wires shared-library targets that do not map
# onto a static wasm archive.

set(GL4ES_SRC_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src)

file(GLOB GL4ES_SOURCES CONFIGURE_DEPENDS
    ${GL4ES_SRC_DIR}/gl/*.c
    ${GL4ES_SRC_DIR}/gl/math/*.c
    ${GL4ES_SRC_DIR}/gl/wrap/*.c
)
# hardext.c holds the driver capability table gl4es probes at init.
list(APPEND GL4ES_SOURCES ${GL4ES_SRC_DIR}/glx/hardext.c)

add_library(GL4ES STATIC ${GL4ES_SOURCES})

target_include_directories(GL4ES
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
            ${GL4ES_SRC_DIR}
)

# NO_LOADER drops dlopen of libGLESv2/libEGL; with NOEGL gl4es asks the
# embedder for every entry point through emscripten_GetProcAddress.
target_compile_definitions(GL4ES
    PRIVATE
        NOX11
        NOEGL
        NO_LOADER
        NO_INIT_CONSTRUCTOR
        NO_GBM
        DEFAULT_ES=2
        STATICLIB
)

target_compile_options(GL4ES PRIVATE -w -fvisibility=hidden)

set_target_properties(GL4ES PROPERTIES OUTPUT_NAME "GL4ES")
