# tcldide-runtime: two wasm targets from shared C source.
#
#   tcldide-runtime-base  — Tcl only (no Tk, no em-x11)
#   tcldide-runtime-tk    — Tcl + Tk + em-x11 (full GUI stack)
#
# The C source (tcldide-runtime.c) uses #ifdef WITH_TK to gate all
# Tk-specific code. The base target does NOT define WITH_TK and links
# libtcl8.6.a + tcl-poll.c + wait_core.c, so the Tcl-only poll delegates
# its blocking wait to the same core the Tk build uses. The Tk target
# defines WITH_TK, links the full em-x11 port, and produces the same
# artifact shape as before.

set(TCLDIDE_DIR "${CMAKE_SOURCE_DIR}/jsbuild")
set(TCL_ARCHIVE "${TCLDIDE_DIR}/lib/libtcl8.6.a")
set(TK_ARCHIVE  "${TCLDIDE_DIR}/lib/libtk8.6.a")

set(TCL_LIBRARY_DIR "${CMAKE_SOURCE_DIR}/ignored-area/third-party/tcl/library")
set(TK_LIBRARY_DIR  "${CMAKE_SOURCE_DIR}/ignored-area/third-party/tk/library")

set(EM_X11_DIR        "${CMAKE_SOURCE_DIR}/../..")
set(EM_X11_BUILD_DIR  "${EM_X11_DIR}/build")
set(EM_X11_LIB_DIR    "${EM_X11_BUILD_DIR}/artifacts")
set(_port_script     "${EM_X11_DIR}/tools/ports/em_x11.py")

# Tcl extension packages built by `make -C ext prep`. The Tcl in this app is
# configured with --disable-load, so `load` cannot open a package, and the ext
# step installs a static archive rather than a loadable module. The archives
# are therefore linked into the runtime and their Init functions register the
# package, which is what a loadable module would have done. A checkout that
# has not run the ext step links neither and the runtime keeps working.
set(TCLDIDE_EXT_ARCHIVES "")
set(TCLDIDE_EXT_DEFINITIONS "")

# The directory names carry the package version the extension reports, which
# is why the glob does not spell it out.
file(GLOB _tdom_archives CONFIGURE_DEPENDS
    "${TCLDIDE_DIR}/lib/tdom*/libtdom*.a")
if(_tdom_archives)
    list(GET _tdom_archives 0 _tdom_archive)
    list(APPEND TCLDIDE_EXT_ARCHIVES "${_tdom_archive}")
    list(APPEND TCLDIDE_EXT_DEFINITIONS TCLDIDE_HAVE_TDOM=1)
    message(STATUS "tcldide-runtime: linking ${_tdom_archive}")
endif()

file(GLOB _rljson_archives CONFIGURE_DEPENDS
    "${TCLDIDE_DIR}/lib/rl_json*/librl_json*.a")
if(_rljson_archives)
    list(GET _rljson_archives 0 _rljson_archive)
    list(APPEND TCLDIDE_EXT_ARCHIVES "${_rljson_archive}")
    # rl_json is built against the Tcl stub library, so the stub table has to
    # be linked too. tclStubLib.c defines tclStubsPtr and Tcl_InitStubs binds
    # it to the interpreter at startup.
    list(APPEND TCLDIDE_EXT_ARCHIVES "${TCLDIDE_DIR}/lib/libtclstub8.6.a")
    list(APPEND TCLDIDE_EXT_DEFINITIONS TCLDIDE_HAVE_RLJSON=1)
    message(STATUS "tcldide-runtime: linking ${_rljson_archive}")
endif()

# ---- prereq guard (shared) ------------------------------------------------

if(NOT EXISTS "${TCL_ARCHIVE}")
    message(STATUS "tcldide-runtime: skipping — ${TCL_ARCHIVE} missing.")
    return()
endif()
if(NOT EXISTS "${TCL_LIBRARY_DIR}/init.tcl")
    message(STATUS "tcldide-runtime: skipping — Tcl script library missing.")
    return()
endif()

# ===========================================================================
# Target 1: tcldide-runtime-base  (Tcl-only, no em-x11)
# ===========================================================================

add_executable(tcldide-runtime-base
    tcldide-runtime.c
    tcl-poll.c
    "${EM_X11_DIR}/native/em_x11/wait_core.c"
    "${CMAKE_SOURCE_DIR}/opt/tcldide.c"
)

target_include_directories(tcldide-runtime-base PRIVATE
    "${TCLDIDE_DIR}/include"
    "${EM_X11_DIR}/native/em_x11"
)

target_link_libraries(tcldide-runtime-base PRIVATE
    ${TCLDIDE_EXT_ARCHIVES}
    "${TCL_ARCHIVE}"
)

target_compile_definitions(tcldide-runtime-base PRIVATE
    ${TCLDIDE_EXT_DEFINITIONS}
)

target_compile_options(tcldide-runtime-base PRIVATE
    ${TCLDIDE_WARN_FLAGS}
)

# The readiness fallback in tcl-poll.c reads one byte to learn whether a pipe
# is readable, then serves it back through __wrap_read, drops it from the
# pushback slot in __wrap_close, and drops the slot of a descriptor that
# __wrap_dup2 replaces. Each wrap flag and the compile definition that
# asserts the matching __real_ symbol both belong together: with only one of
# them the byte is either dropped or the link fails on an undefined __wrap or
# __real symbol.
target_compile_definitions(tcldide-runtime-base PRIVATE
    TCL_POLL_HAVE_READ_WRAP=1
    TCL_POLL_HAVE_CLOSE_WRAP=1
    TCL_POLL_HAVE_DUP2_WRAP=1
)

target_link_options(tcldide-runtime-base PRIVATE
    "SHELL:-s MODULARIZE=1"
    "SHELL:-s EXPORT_ES6=1"
    "SHELL:-s EXPORT_NAME=createTcldideRuntimeBase"
    "SHELL:-s JSPI=1"
    "SHELL:-s ENVIRONMENT=web"
    # Tcl enables its zlib channel when the host has zlib headers, so the
    # tclZlib object needs the Emscripten zlib port at link time.
    "SHELL:-sUSE_ZLIB=1"
    "SHELL:--pre-js ${CMAKE_CURRENT_SOURCE_DIR}/pre-env.js"
    "SHELL:-s ALLOW_MEMORY_GROWTH=1"
    "SHELL:-s ALLOW_TABLE_GROWTH=1"
    "SHELL:-s FORCE_FILESYSTEM=1"
    "SHELL:-s EXPORTED_RUNTIME_METHODS=['ccall','cwrap','UTF8ToString','FS','stringToUTF8','lengthBytesUTF8','addFunction']"
    "SHELL:-s EXPORTED_FUNCTIONS=['_main','_tcldide_eval','_tcldide_eval_async','_tcldide_result','_tcldide_get_var','_tcldide_set_var','_malloc','_free']"
    "SHELL:-s JSPI_EXPORTS='main,__main_argc_argv,tcldide_eval_async'"
    "SHELL:-Wl,--wrap=read"
    "SHELL:-Wl,--wrap=close"
    "SHELL:-Wl,--wrap=dup2"
    "SHELL:-Wl,--error-limit=0"
    "SHELL:--profiling-funcs"
    "SHELL:--preload-file ${TCL_LIBRARY_DIR}@/tcl"
)

set_target_properties(tcldide-runtime-base PROPERTIES
    SUFFIX ".js"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/artifacts/tcldide-runtime-base"
)

# ===========================================================================
# Target 2: tcldide-runtime-tk  (Tcl + Tk + em-x11, full GUI stack)
# ===========================================================================

if(NOT EXISTS "${TK_ARCHIVE}")
    message(STATUS "tcldide-runtime-tk: skipping — ${TK_ARCHIVE} missing. Run `make tkinstall` first.")
    return()
endif()
if(NOT EXISTS "${TK_LIBRARY_DIR}/tk.tcl")
    message(STATUS "tcldide-runtime-tk: skipping — Tk script library missing.")
    return()
endif()
if(NOT EXISTS "${EM_X11_BUILD_DIR}/CMakeCache.txt")
    message(STATUS "tcldide-runtime-tk: skipping — em-x11 not configured at ${EM_X11_BUILD_DIR}. Run `cd ../.. && pnpm build:native` once to bootstrap.")
    return()
endif()

file(GLOB_RECURSE EM_X11_SRC CONFIGURE_DEPENDS
    "${EM_X11_DIR}/native/dix/*.c"
    "${EM_X11_DIR}/native/em_x11/*.c"
    "${EM_X11_DIR}/native/em_x11/*.h"
    "${EM_X11_DIR}/native/Xext/*.c"
    "${EM_X11_DIR}/native/render/*.c"
    "${EM_X11_DIR}/native/xkb/*.c"
    "${EM_X11_DIR}/native/glx/*.c"
    "${EM_X11_DIR}/native/include/*.h"
)
add_custom_command(
    OUTPUT "${EM_X11_LIB_DIR}/libX11.a"
    COMMAND ${CMAKE_COMMAND} --build "${EM_X11_BUILD_DIR}"
    DEPENDS ${EM_X11_SRC}
    COMMENT "Building em-x11 (port finds archives in ${EM_X11_LIB_DIR})"
    VERBATIM
)
add_custom_target(em_x11_static_build DEPENDS "${EM_X11_LIB_DIR}/libX11.a")

add_executable(tcldide-runtime-tk
    tcldide-runtime.c
    "${CMAKE_SOURCE_DIR}/opt/tcldide.c"
)
add_dependencies(tcldide-runtime-tk em_x11_static_build)

target_compile_definitions(tcldide-runtime-tk PRIVATE
    WITH_TK
)

target_include_directories(tcldide-runtime-tk PRIVATE
    "${TCLDIDE_DIR}/include"
    "${TCLDIDE_DIR}/include/tk"
    "${EM_X11_DIR}/native/include"
    "${EM_X11_DIR}/native/em_x11"
)

target_link_libraries(tcldide-runtime-tk PRIVATE
    ${TCLDIDE_EXT_ARCHIVES}
    "${TK_ARCHIVE}"
    "${TCL_ARCHIVE}"
)

target_compile_definitions(tcldide-runtime-tk PRIVATE
    ${TCLDIDE_EXT_DEFINITIONS}
)

target_compile_options(tcldide-runtime-tk PRIVATE
    ${TCLDIDE_WARN_FLAGS}
)

# ---- default Host bundle ------------------------------------------------
#
# src/default-host.ts compiles to build/artifacts/em-x11-default-host.js
# through Vite. The Tk link inlines that file with --pre-js, so a stale
# copy ships an old Host without any build error. Generate it here and
# make the link depend on the artifact instead of asking the caller to
# remember `pnpm build:host`.
#
# No network access is involved. Vite and its plugins come from
# node_modules, which `pnpm install` already populated.

set(EM_X11_HOST_BUNDLE "${EM_X11_LIB_DIR}/em-x11-default-host.js")

find_program(NODE_EXECUTABLE node)
if(NOT NODE_EXECUTABLE)
    message(FATAL_ERROR "tcldide-runtime-tk: node not found. The default Host bundle is produced by Vite.")
endif()
set(EM_X11_VITE "${EM_X11_DIR}/node_modules/vite/bin/vite.js")
if(NOT EXISTS "${EM_X11_VITE}")
    message(FATAL_ERROR "tcldide-runtime-tk: ${EM_X11_VITE} missing. Run pnpm install in ${EM_X11_DIR}.")
endif()

# Every TypeScript source under src/ can end up in the bundle, so any of
# them counts as a dependency. CONFIGURE_DEPENDS makes the glob re-run at
# build time so a newly added file is picked up without a manual
# reconfigure.
file(GLOB_RECURSE EM_X11_HOST_SOURCES CONFIGURE_DEPENDS
    "${EM_X11_DIR}/src/*.ts"
)
list(APPEND EM_X11_HOST_SOURCES
    "${EM_X11_DIR}/vite.host.config.ts"
    "${EM_X11_DIR}/package.json"
)

add_custom_command(
    OUTPUT "${EM_X11_HOST_BUNDLE}"
    COMMAND "${NODE_EXECUTABLE}" "${EM_X11_VITE}" build -c vite.host.config.ts
    WORKING_DIRECTORY "${EM_X11_DIR}"
    DEPENDS ${EM_X11_HOST_SOURCES}
    COMMENT "Building the em-x11 default Host bundle"
    VERBATIM
)
add_custom_target(em_x11_host_bundle DEPENDS "${EM_X11_HOST_BUNDLE}")
add_dependencies(tcldide-runtime-tk em_x11_host_bundle)

# The port injects the default Host only during the compile phase, and
# CMake compiles and links as separate emcc invocations, so the --pre-js
# from process_args never reaches the link. Add it here as well.
set(_em_x11_host_prejs "SHELL:--pre-js ${EM_X11_HOST_BUNDLE}")

target_link_options(tcldide-runtime-tk PRIVATE
    "SHELL:--use-port=${_port_script}"
    ${_em_x11_host_prejs}
    "SHELL:-s MODULARIZE=1"
    "SHELL:-s EXPORT_ES6=1"
    "SHELL:-s EXPORT_NAME=createTcldideRuntimeTk"
    "SHELL:-s JSPI=1"
    # The Tk runtime is hosted in a Worker as well as on the page, so the
    # glue has to detect both. The Worker path is what a real deployment
    # uses; keeping web here as well lets the same artifact load directly
    # from a page for debugging.
    "SHELL:-s ENVIRONMENT=web,worker"
    # Same zlib requirement as the base target.
    "SHELL:-sUSE_ZLIB=1"
    "SHELL:--pre-js ${CMAKE_CURRENT_SOURCE_DIR}/pre-env.js"
    "SHELL:-s ALLOW_MEMORY_GROWTH=1"
    "SHELL:-s ALLOW_TABLE_GROWTH=1"
    "SHELL:-s FORCE_FILESYSTEM=1"
    "SHELL:-s EXPORTED_RUNTIME_METHODS=['ccall','cwrap','UTF8ToString','FS','stringToUTF8','lengthBytesUTF8','addFunction']"
    # The loop ownership counters are exported so a probe can read the
    # wait core frame stack from JS instead of inferring it from timing.
    "SHELL:-s EXPORTED_FUNCTIONS=['_main','_tick','_tcldide_eval','_tcldide_eval_queue','_tcldide_pending_run','_tcldide_pending_wait','_tcldide_pending_state','_tcldide_pending_rc','_tcldide_pending_result','_tcldide_result','_tcldide_refusal','_tcldide_get_var','_tcldide_set_var','_tcldide_push_key_text','_tcldide_pump_ticks','_tcldide_pump_refusals','_tcldide_pump_events','_tcldide_pump_max_batch','_em_x11_loop_depth','_em_x11_loop_is_evaluating','_em_x11_screen_resize','_em_x11_apply_pending_screen_size','_em_x11_push_button_event','_em_x11_push_motion_event','_em_x11_push_key_event','_em_x11_push_key_event_kc','_em_x11_install_keysym','_em_x11_push_expose_event','_em_x11_push_map_request','_em_x11_push_reparent_notify','_em_x11_xim_preedit_start','_em_x11_xim_preedit_draw','_em_x11_xim_preedit_done','_malloc','_free']"
    "SHELL:-s JSPI_EXPORTS='tick,main,__main_argc_argv,tcldide_eval,tcldide_eval_queue,tcldide_pending_run,tcldide_pending_wait'"
    # poll.c probes a non-Display fd by reading one byte when FIONREAD is
    # unavailable, which is the case for every Emscripten pipe. The Tk
    # runtime never linked the read wrap, so Tcl's first channel read lost
    # that byte. --wrap=read serves it back through __wrap_read.
    # --wrap=close and --wrap=dup2 clear the pushback slot of a descriptor
    # that a close or dup2 replaces, so a reused fd number cannot inherit a
    # byte from the dead stream. All three symbols live in libX11.a; the
    # wrap redirects every call site and chains to __real_*.
    "SHELL:-Wl,--wrap=read"
    "SHELL:-Wl,--wrap=close"
    "SHELL:-Wl,--wrap=dup2"
    "SHELL:-Wl,--error-limit=0"
    "SHELL:--profiling-funcs"
    "SHELL:--preload-file ${TCL_LIBRARY_DIR}@/tcl"
    "SHELL:--preload-file ${TK_LIBRARY_DIR}@/tk"
)

set_target_properties(tcldide-runtime-tk PROPERTIES
    SUFFIX ".js"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/artifacts/tcldide-runtime-tk"
)

# add_dependencies only orders the Host build before the link. LINK_DEPENDS
# makes the file a real link input, so a rebuilt Host relinks the runtime
# instead of leaving the previous inline copy in place.
set_property(TARGET tcldide-runtime-tk APPEND PROPERTY LINK_DEPENDS "${EM_X11_HOST_BUNDLE}")
