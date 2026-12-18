cmake_minimum_required(VERSION 3.20)

# em-x11's Xlib implementation, split into the same archive set a real X
# system ships, so demos and downstream consumers can link with the
# standard `-lX11 -lXext -lXrender -lXft -lfontconfig -lGLX` flags
# instead of one fat `em_x11_static` blob.
#
# Build products:
#   - libX11.a         (CMake target: X11)         Xlib core + Xt/Xaw stubs + Tk shims
#   - libXext.a        (CMake target: Xext)        XShape, RandR screen change
#   - libXrender.a     (CMake target: Xrender)     XRender
#   - libfontconfig.a  (CMake target: fontconfig)  fontconfig shim
#   - libXft.a         (CMake target: Xft)         Xft
#   - libGLX.a         (CMake target: GLX)         glX* (libGL itself comes from emscripten)
#   - libem_x11.so      (CMake target: em_x11_side)  single SIDE_MODULE for Pyodide dlopen
#
# The static archives expose the standard X11 include path through their
# INTERFACE_INCLUDE_DIRECTORIES, so in-tree consumers (third-party libXt
# etc.) and demos can either link the CMake target directly or just
# reach for `-lXft` after wiring `-L` at the em_x11 binary dir.

option(EM_X11_BUILD_SIDE_MODULE "Also build em-x11 as an Emscripten SIDE_MODULE" OFF)
option(EM_X11_HIDE_INTERNAL_SYMBOLS "Apply -fvisibility=hidden to the static archives (smaller demo wasm). Turn OFF when consumers will relink into a side module that needs to export Xlib." ON)

set(EM_X11_PUBLIC_HEADERS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include")

# Sources per archive, organised to mirror the xorg source tree layout:
#
#   dix/        — xserver/dix/        (device-independent X layer)
#   Xext/       — xserver/Xext/       (built-in extensions: SHAPE, ...)
#   render/     — xserver/render/     (RENDER extension)
#   xkb/        — xserver/xkb/        (XKB extension)
#   glx/        — xserver/glx/        (GLX extension)
#   libX11/     — libX11/src/         (Xlib client API drawing + text + Xrm)
#   em_x11/      — em-x11–specific     (wasm bridges, browser glue, etc.)
#
# Files in em_x11/ have no direct xorg counterpart.
set(EM_X11_LIBC_OVERRIDE_SOURCES
    em_x11/wait_core.c
    em_x11/poll.c
    em_x11/signal.c
    em_x11/fork.c
    em_x11/process.c
)
set(EM_X11_X11_SOURCES
    em_x11/display_init.c
    em_x11/dialog_wait.c
    em_x11/draw_utils.c
    dix/window.c
    dix/gc.c
    libX11/FillRct.c
    libX11/DrRect.c
    libX11/FillRcts.c
    libX11/DrLine.c
    libX11/DrLines.c
    libX11/DrSegs.c
    libX11/DrPoint.c
    libX11/DrPoints.c
    libX11/DrArc.c
    libX11/DrArcs.c
    libX11/FillArc.c
    libX11/FillArcs.c
    libX11/FillPoly.c
    libX11/Clear.c
    libX11/ClearArea.c
    libX11/CopyArea.c
    libX11/CopyPlane.c
    libX11/PutImage.c
    libX11/AllCells.c
    libX11/AllowEv.c
    libX11/ChActPGb.c
    libX11/ChClMode.c
    libX11/ICWrap.c
    libX11/ImUtil.c
    libX11/LiICmaps.c
    libX11/Macros.c
    libX11/QuCurShp.c
    libX11/SetTxtProp.c
    libX11/StBytes.c
    libX11/StColor.c
    libX11/TextExt16.c
    libX11/utf8Text.c
    libX11/utf8WMProps.c
    libX11/WinEvent.c
    dix/events.c
    dix/enterleave.c
    em_x11/event_queue.c
    em_x11/send_event.c
    em_x11/keysym.c
    dix/atom.c
    dix/property.c
    dix/selection.c
    dix/colormap.c
    em_x11/error.c
    dix/dixfonts.c
    em_x11/wm_hints.c
    libX11/Xrm.c
    dix/pixmap.c
    em_x11/xim_bridge.c
    dix/region.c
    libX11/Text16.c
    libX11/ImText.c
    dix/cursor.c
    xkb/xkb.c
    em_x11/bridges.c
    em_x11/threading.c
)
set(EM_X11_XEXT_SOURCES       Xext/shape.c Xext/randr.c)
set(EM_X11_XRENDER_SOURCES    render/render.c)
set(EM_X11_FONTCONFIG_SOURCES em_x11/fc_stubs.c)
set(EM_X11_XFT_SOURCES        em_x11/xft_bridge.c)
set(EM_X11_GLX_SOURCES        glx/glx.c)
# gl4es-backed GLX. Built as its own archive so a demo opts in by linking
# it ahead of libGLX.a; archive semantics keep the two extractions apart.
set(EM_X11_GLX_GL4ES_SOURCES  glx/glx_gl4es.c)

# Combined list used only by the side-module path -- Pyodide dlopens one
# .so, so everything still needs to land in a single artifact there.
set(EM_X11_ALL_SOURCES
    ${EM_X11_LIBC_OVERRIDE_SOURCES}
    ${EM_X11_X11_SOURCES}
    ${EM_X11_XEXT_SOURCES}
    ${EM_X11_XRENDER_SOURCES}
    ${EM_X11_FONTCONFIG_SOURCES}
    ${EM_X11_XFT_SOURCES}
    ${EM_X11_GLX_SOURCES}
)

# --- Static archives ----------------------------------------------------------

# em_x11_add_static_lib(<target> <output_name> <sources...>)
# -- adds a STATIC library with our standard include dirs, warnings, and
# visibility knobs. Output name drops any prefix so files are libX11.a,
# libXext.a, ... -- exactly what a standard `-l<name>` resolves to.
function(em_x11_add_static_lib target output_name)
    add_library(${target} STATIC ${ARGN})

    target_include_directories(${target}
        PUBLIC  ${EM_X11_PUBLIC_HEADERS_DIR}
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/em_x11
                ${CMAKE_CURRENT_SOURCE_DIR}/libX11
    )

    target_compile_options(${target} PRIVATE ${EM_X11_WARN_FLAGS} -fPIC)
    if(EM_X11_HIDE_INTERNAL_SYMBOLS)
        target_compile_options(${target} PRIVATE -fvisibility=hidden)
    endif()

    set_target_properties(${target} PROPERTIES
        OUTPUT_NAME "${output_name}"
        PREFIX "lib"
    )
endfunction()

em_x11_add_static_lib(em_x11_libc_override em_x11_libc_override ${EM_X11_LIBC_OVERRIDE_SOURCES})
em_x11_add_static_lib(X11        X11        ${EM_X11_X11_SOURCES})
em_x11_add_static_lib(Xext       Xext       ${EM_X11_XEXT_SOURCES})
em_x11_add_static_lib(Xrender    Xrender    ${EM_X11_XRENDER_SOURCES})
em_x11_add_static_lib(fontconfig fontconfig ${EM_X11_FONTCONFIG_SOURCES})
em_x11_add_static_lib(Xft        Xft        ${EM_X11_XFT_SOURCES})
em_x11_add_static_lib(GLX        GLX        ${EM_X11_GLX_SOURCES})

if(TARGET GL4ES)
    em_x11_add_static_lib(GLX4ES GLX4ES ${EM_X11_GLX_GL4ES_SOURCES})
    target_link_libraries(GLX4ES PUBLIC X11 GL4ES)
endif()

# Inter-archive PUBLIC link.  em_x11_libc_override provides poll/select
# overrides, fork/vfork/_exit, and signal delivery; X11 depends on it.
target_link_libraries(X11        PUBLIC em_x11_libc_override)
target_link_libraries(Xext       PUBLIC X11)
target_link_libraries(Xrender    PUBLIC X11)
target_link_libraries(fontconfig PUBLIC X11)
target_link_libraries(Xft        PUBLIC Xrender fontconfig X11)
target_link_libraries(GLX        PUBLIC X11)

# JS-side bridges live in em_x11/bridges.c via EM_JS, so they're embedded in
# libX11.a itself (works under both static link and SIDE_MODULE dlopen).

# --- Side modules (Pyodide path; disabled by default) --------------------------
#
# Real X ships split shared libraries (libX11.so, libXext.so, …) with proper
# NEEDED chains.  We mirror that: each sub-library builds its own SIDE_MODULE.
# Pyodide's dlopen cascades through the NEEDED graph at load time, exactly
# like ld.so does on Linux.

if(EM_X11_BUILD_SIDE_MODULE)

    # em_x11_add_side_module(<target> <output_name> <sources...>)
    # -- adds a SHARED library target for the side-module (dlopen) path with
    # standard include dirs, -fPIC, and -sSIDE_MODULE=1.
    function(em_x11_add_side_module target output_name)
        add_library(${target} SHARED ${ARGN})

        target_include_directories(${target}
            PUBLIC  ${EM_X11_PUBLIC_HEADERS_DIR}
            PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/em_x11
                    ${CMAKE_CURRENT_SOURCE_DIR}/libX11
        )

        target_compile_options(${target}
            PRIVATE ${EM_X11_WARN_FLAGS}
                    -fPIC
        )

        # The wait core's event-driven sleep is an async JS import, which a
        # side module cannot add: the host that mounts the module owns the
        # import table, and an unknown async import fails at instantiation.
        # Such a build keeps emscripten_sleep. Its wake call still compiles
        # and runs, as a synchronous EM_JS that resolves the resolvers a
        # host sleep registers in globalThis.emX11WakeWaiters. A host that
        # does not register there keeps the plain interval.
        #
        # A side module also cannot link --wrap=read, so poll.c's readiness
        # fallback cannot return the byte it consumes. The explicit loss
        # switch states that this build accepts the drop and keeps counters
        # for it, instead of leaving the loss silent.
        target_compile_definitions(${target} PRIVATE
            EM_X11_SIDE_MODULE=1
            EM_X11_POLL_ALLOW_BYTE_LOSS=1
        )

        target_link_options(${target}
            PRIVATE
                "SHELL:-s SIDE_MODULE=1"
                "SHELL:-s ERROR_ON_UNDEFINED_SYMBOLS=0"
        )

        set_target_properties(${target} PROPERTIES
            OUTPUT_NAME "${output_name}"
            SUFFIX ".so"
            PREFIX "lib"
        )
    endfunction()

    # Split side modules, matching the static-archive split and real X's
    # shared-library layout.  The target_link_libraries calls create the
    # NEEDED entries so Pyodide's recursive dlopen auto-cascades.
    #
    #   libem_x11_libc_override.so   poll/select/fork/vfork/_exit overrides + signal delivery
    #   libX11.so               NEEDED libem_x11_libc_override.so
    #   libXext.so              NEEDED libX11.so
    #   libXrender.so           NEEDED libX11.so
    #   libfontconfig.so        NEEDED libX11.so
    #   libXft.so               NEEDED libXrender.so libfontconfig.so libX11.so

    em_x11_add_side_module(em_x11_libc_override_side em_x11_libc_override ${EM_X11_LIBC_OVERRIDE_SOURCES})
    em_x11_add_side_module(em_x11_X11_side        X11         ${EM_X11_X11_SOURCES})
    target_link_libraries(em_x11_X11_side PRIVATE em_x11_libc_override_side)

    em_x11_add_side_module(em_x11_Xext_side       Xext        ${EM_X11_XEXT_SOURCES})
    target_link_libraries(em_x11_Xext_side PRIVATE em_x11_X11_side)

    em_x11_add_side_module(em_x11_Xrender_side    Xrender     ${EM_X11_XRENDER_SOURCES})
    target_link_libraries(em_x11_Xrender_side PRIVATE em_x11_X11_side)

    em_x11_add_side_module(em_x11_fontconfig_side fontconfig  ${EM_X11_FONTCONFIG_SOURCES})
    target_link_libraries(em_x11_fontconfig_side PRIVATE em_x11_X11_side)

    em_x11_add_side_module(em_x11_Xft_side        Xft         ${EM_X11_XFT_SOURCES})
    target_link_libraries(em_x11_Xft_side
        PRIVATE em_x11_Xrender_side em_x11_fontconfig_side em_x11_X11_side)

    # GLX is deliberately skipped — pyodide-tk doesn't use OpenGL.

    add_custom_target(side-modules ALL
        DEPENDS em_x11_libc_override_side em_x11_X11_side em_x11_Xext_side
                em_x11_Xrender_side em_x11_fontconfig_side em_x11_Xft_side)

endif()

# Auto-generate library_em-x11.js from bridges.c + preamble + custom files.
# Runs at configure time so the file always exists before compilation.
find_package(Python3 COMPONENTS Interpreter)
set(_lib_out "${CMAKE_CURRENT_SOURCE_DIR}/src/lib/library_em-x11.js")
set(_lib_preamble "${CMAKE_CURRENT_SOURCE_DIR}/src/lib/library_em-x11.preamble.js")
set(_lib_custom "${CMAKE_CURRENT_SOURCE_DIR}/src/lib/library_em-x11.custom.js")
set(_bridges_c "${CMAKE_CURRENT_SOURCE_DIR}/em_x11/bridges.c")
set(_generator "${CMAKE_CURRENT_SOURCE_DIR}/tools/generate-js-library.py")

execute_process(
    COMMAND "${Python3_EXECUTABLE}" "${_generator}"
            "${_bridges_c}" "${_lib_preamble}" "${_lib_custom}" "${_lib_out}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    RESULT_VARIABLE _gen_result
    OUTPUT_VARIABLE _gen_output
    ERROR_VARIABLE _gen_error
)
if(NOT _gen_result EQUAL 0)
    message(WARNING "generate-js-library.py failed: ${_gen_error}")
else()
    message(STATUS "generate-js-library: ${_gen_output}")
endif()

add_custom_target(generate-js-library ALL
    COMMAND "${Python3_EXECUTABLE}" "${_generator}"
            "${_bridges_c}" "${_lib_preamble}" "${_lib_custom}" "${_lib_out}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    COMMENT "Generating library_em-x11.js from bridges.c"
    VERBATIM
)

add_custom_target(check-bridge-sync
    COMMAND "${Python3_EXECUTABLE}" "${_generator}"
            "${_bridges_c}" "${_lib_preamble}" "${_lib_custom}" "${_lib_out}"
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tools/check-bridge-sync.sh"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    COMMENT "Verifying bridges.c ↔ library_em-x11.js sync"
    VERBATIM
)
