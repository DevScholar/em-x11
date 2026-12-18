# Fork capability. It is part of the default build: the pass plugin is a
# normal build product and every target that uses fork goes through the same
# pipeline.
#
# The fork pass is a whole module IR transform. It cannot run through
# -fpass-plugin here, because a demo links static archives that the compile
# stage never sees. Instead the named sources are compiled to bitcode, linked
# into one module, transformed, and compiled back to an object that the normal
# emcc link picks up. The kernel has to be one of the sources, because the pass
# reads the per process data sections out of the module it transforms. It comes
# from native/em_x11/fork_kernel.c through the em_x11_fork component, so a
# caller names only its own sources:
#
#   include(em_x11_fork_pass)
#   em_x11_add_fork_source(fork-hello src/fork_program.c)
#
# The plugin is cached in the build tree and its sentinel records the LLVM
# version, the pass source digest and the compile flags. A build reuses the
# cached copy when all three still match and rebuilds it against the opt it
# found when one of them changed, so a host with another LLVM release works
# without a flag. Only a missing tool stops configure. cmake/em_x11_fork_plugin.cmake
# does the check and the build, and docs/sandbox-build.md records what a host
# has to install.

set(EM_X11_FORK_OPT
    ""
    CACHE FILEPATH "opt binary that loads the fork pass plugin")
set(EM_X11_FORK_LLVM_INCLUDE
    ""
    CACHE PATH "LLVM headers the pass plugin compiles against")
set(EM_X11_FORK_HOST_CXX
    ""
    CACHE FILEPATH "host C++ compiler that builds the fork pass plugin")

set(EM_X11_FORK_PLUGIN_SOURCE
    "${CMAKE_SOURCE_DIR}/tools/fork-pass/forkable_coroutinize_pass.cpp")
set(EM_X11_FORK_PLUGIN
    "${CMAKE_BINARY_DIR}/fork-pass/forkable_coroutinize.so")
set(EM_X11_FORK_PLUGIN_SENTINEL
    "${CMAKE_BINARY_DIR}/fork-pass/plugin.sentinel")
set(EM_X11_FORK_PLUGIN_FLAGS
    "-std=c++17 -O2 -fPIC -fno-rtti -fno-exceptions")

# Every configure error names the same note, so the fix is one step away.
# Adjacent quoted arguments are separate arguments to a CMake function, so the
# pieces are joined here instead of reaching message() as a list.
function(em_x11_fork_fail)
    string(CONCAT message ${ARGN})
    string(APPEND message
        "\nThe fork pass is part of the default build and needs a host LLVM "
        "toolchain plus a host C++ compiler. docs/sandbox-build.md records "
        "how a sandbox without root installs them, and "
        "env/bootstrap.sh --llvm unpacks a matching opt, llvm-link and "
        "llvm-dis with the headers.")
    message(FATAL_ERROR "${message}")
endfunction()

# --- opt, llvm-link and llvm-dis ---------------------------------------------
#
# The order is the explicit variables, then opt on PATH, then the prefixes a
# host LLVM or the Emscripten SDK usually uses. Whichever opt is found decides
# the LLVM version the plugin is built for, so a second release on the host
# needs no flag.

if(NOT EM_X11_FORK_OPT AND DEFINED ENV{EM_X11_FORK_OPT})
    set(EM_X11_FORK_OPT "$ENV{EM_X11_FORK_OPT}")
endif()
if(NOT EM_X11_FORK_OPT)
    find_program(EM_X11_FORK_OPT NAMES opt)
endif()
if(NOT EM_X11_FORK_OPT)
    set(em_x11_fork_opt_candidates)
    if(DEFINED ENV{EMSDK})
        list(APPEND em_x11_fork_opt_candidates "$ENV{EMSDK}/upstream/bin/opt")
    endif()
    if(DEFINED ENV{LLVM_ROOT})
        list(APPEND em_x11_fork_opt_candidates "$ENV{LLVM_ROOT}/bin/opt")
    endif()
    file(GLOB em_x11_fork_versioned_opt "/usr/lib/llvm-*/bin/opt")
    if(em_x11_fork_versioned_opt)
        list(SORT em_x11_fork_versioned_opt)
        list(REVERSE em_x11_fork_versioned_opt)
        list(APPEND em_x11_fork_opt_candidates ${em_x11_fork_versioned_opt})
    endif()
    list(APPEND em_x11_fork_opt_candidates
        "/usr/local/opt/llvm/bin/opt"
        "/opt/llvm/bin/opt"
        "$ENV{HOME}/em-x11-env/llvm/bin/opt")
    foreach(em_x11_fork_candidate ${em_x11_fork_opt_candidates})
        if(NOT EM_X11_FORK_OPT AND EXISTS "${em_x11_fork_candidate}")
            set(EM_X11_FORK_OPT "${em_x11_fork_candidate}")
        endif()
    endforeach()
endif()
if(NOT EM_X11_FORK_OPT)
    em_x11_fork_fail(
        "The fork pass needs a host opt and none was found.\n"
        "Set -DEM_X11_FORK_OPT=/path/to/opt, export EM_X11_FORK_OPT, or "
        "install the LLVM tools of the release emcc uses, for example "
        "\"apt install llvm\" or the Emscripten SDK's upstream bin directory.")
endif()
if(NOT EXISTS "${EM_X11_FORK_OPT}")
    em_x11_fork_fail(
        "EM_X11_FORK_OPT points at ${EM_X11_FORK_OPT}, which does not exist.\n"
        "Set it to the opt of an installed LLVM release.")
endif()

get_filename_component(em_x11_fork_opt_directory "${EM_X11_FORK_OPT}" DIRECTORY)
foreach(em_x11_fork_tool llvm-link llvm-dis)
    if(NOT EXISTS "${em_x11_fork_opt_directory}/${em_x11_fork_tool}")
        em_x11_fork_fail(
            "${em_x11_fork_tool} was not found next to ${EM_X11_FORK_OPT}.\n"
            "Install the complete LLVM tool set of that release, so opt, "
            "llvm-link and llvm-dis sit in one directory, or point "
            "-DEM_X11_FORK_OPT at a directory that holds all three.")
    endif()
endforeach()
set(EM_X11_FORK_LLVM_LINK "${em_x11_fork_opt_directory}/llvm-link")
set(EM_X11_FORK_LLVM_DIS "${em_x11_fork_opt_directory}/llvm-dis")

# --- LLVM headers ------------------------------------------------------------

if(NOT EM_X11_FORK_LLVM_INCLUDE)
    set(em_x11_fork_include_candidates
        "${em_x11_fork_opt_directory}/../include")
    if(DEFINED ENV{LLVM_ROOT})
        list(APPEND em_x11_fork_include_candidates "$ENV{LLVM_ROOT}/include")
    endif()
    file(GLOB em_x11_fork_versioned_include "/usr/lib/llvm-*/include")
    if(em_x11_fork_versioned_include)
        list(SORT em_x11_fork_versioned_include)
        list(REVERSE em_x11_fork_versioned_include)
        list(APPEND em_x11_fork_include_candidates
            ${em_x11_fork_versioned_include})
    endif()
    list(APPEND em_x11_fork_include_candidates
        "/usr/local/opt/llvm/include"
        "/opt/llvm/include"
        "$ENV{HOME}/em-x11-env/llvm/include")
    foreach(em_x11_fork_candidate ${em_x11_fork_include_candidates})
        if(NOT EM_X11_FORK_LLVM_INCLUDE
           AND EXISTS "${em_x11_fork_candidate}/llvm/IR/PassManager.h")
            set(EM_X11_FORK_LLVM_INCLUDE "${em_x11_fork_candidate}")
        endif()
    endforeach()
endif()
if(NOT EM_X11_FORK_LLVM_INCLUDE)
    em_x11_fork_fail(
        "LLVM headers were not found next to ${EM_X11_FORK_OPT} or in a "
        "usual prefix.\n"
        "Install the development headers of that LLVM release, for example "
        "\"apt install llvm-dev\" or \"apt install llvm-<version>-dev\", or "
        "set -DEM_X11_FORK_LLVM_INCLUDE=/path/to/include.")
endif()
get_filename_component(EM_X11_FORK_LLVM_INCLUDE
                       "${EM_X11_FORK_LLVM_INCLUDE}" ABSOLUTE)
if(NOT EXISTS "${EM_X11_FORK_LLVM_INCLUDE}/llvm/IR/PassManager.h")
    em_x11_fork_fail(
        "LLVM headers were not found at ${EM_X11_FORK_LLVM_INCLUDE}.\n"
        "Set -DEM_X11_FORK_LLVM_INCLUDE to the include directory of an LLVM "
        "release, or install its development package.")
endif()

# --- host C++ compiler -------------------------------------------------------

if(NOT EM_X11_FORK_HOST_CXX AND DEFINED ENV{CXX})
    set(EM_X11_FORK_HOST_CXX "$ENV{CXX}")
endif()
if(NOT EM_X11_FORK_HOST_CXX)
    # The plugin is a host shared library, so the Emscripten clang cannot build
    # it. Look through PATH in order and skip the SDK, which comes first after
    # emsdk_env.sh and targets wasm.
    string(REPLACE ":" ";" em_x11_fork_path_entries "$ENV{PATH}")
    foreach(em_x11_fork_path_entry ${em_x11_fork_path_entries})
        if(em_x11_fork_path_entry MATCHES "emsdk")
            continue()
        endif()
        foreach(em_x11_fork_host_name c++ g++ clang++)
            if(NOT EM_X11_FORK_HOST_CXX
               AND EXISTS "${em_x11_fork_path_entry}/${em_x11_fork_host_name}")
                set(EM_X11_FORK_HOST_CXX
                    "${em_x11_fork_path_entry}/${em_x11_fork_host_name}")
            endif()
        endforeach()
    endforeach()
endif()
if(NOT EM_X11_FORK_HOST_CXX)
    em_x11_fork_fail(
        "The fork pass plugin is a host shared library and no host C++ "
        "compiler was found.\n"
        "Install g++ or clang++, or set -DEM_X11_FORK_HOST_CXX=/path/to/c++ "
        "or export CXX. It has to use the same C++ runtime as opt.")
endif()

# A compiler that targets wasm cannot host the plugin, so the build stops with
# the reason instead of a shared object opt cannot load.
execute_process(
    COMMAND "${EM_X11_FORK_HOST_CXX}" -dumpmachine
    OUTPUT_VARIABLE em_x11_fork_host_machine
    ERROR_VARIABLE em_x11_fork_host_machine
    RESULT_VARIABLE em_x11_fork_host_result)
string(STRIP "${em_x11_fork_host_machine}" em_x11_fork_host_machine)
if(NOT em_x11_fork_host_result EQUAL 0
   OR em_x11_fork_host_machine MATCHES "wasm")
    em_x11_fork_fail(
        "${EM_X11_FORK_HOST_CXX} is not a host C++ compiler "
        "(it reports ${em_x11_fork_host_machine}).\n"
        "Set -DEM_X11_FORK_HOST_CXX to a compiler for this host that uses "
        "the same C++ runtime as opt.")
endif()

# --- cached plugin build -----------------------------------------------------
#
# The target runs on every build. It reuses the plugin when the sentinel still
# matches the opt version, the pass source digest and the compile flags, and
# rebuilds it otherwise. The build ends with one opt run that loads the plugin,
# so a wrong C++ runtime or a broken source fails here with the loader output.

add_custom_target(em_x11_fork_pass ALL
    COMMAND "${CMAKE_COMMAND}"
            "-DPLUGIN=${EM_X11_FORK_PLUGIN}"
            "-DSENTINEL=${EM_X11_FORK_PLUGIN_SENTINEL}"
            "-DSOURCE=${EM_X11_FORK_PLUGIN_SOURCE}"
            "-DOPT=${EM_X11_FORK_OPT}"
            "-DHOST_CXX=${EM_X11_FORK_HOST_CXX}"
            "-DLLVM_INCLUDE=${EM_X11_FORK_LLVM_INCLUDE}"
            "-DPLUGIN_FLAGS=${EM_X11_FORK_PLUGIN_FLAGS}"
            -P "${CMAKE_CURRENT_LIST_DIR}/em_x11_fork_plugin.cmake"
    COMMENT "Fork pass plugin"
    VERBATIM)

# em_x11_add_fork_source(<target> [source...])
#
# Adds the sources and the library's fork kernel to <target> as one transformed
# object. The kernel is added here, so a caller never names it.
function(em_x11_add_fork_source target)
    if(NOT TARGET ${target})
        message(FATAL_ERROR
            "em_x11_add_fork_source(${target}) needs an existing target.")
    endif()
    if(NOT TARGET em_x11_fork)
        message(FATAL_ERROR
            "em_x11_add_fork_source(${target}) needs the em_x11_fork "
            "component. Add the native library before the target.")
    endif()
    get_target_property(kernel_source em_x11_fork EM_X11_FORK_KERNEL_SOURCE)
    if(NOT kernel_source OR NOT EXISTS "${kernel_source}")
        message(FATAL_ERROR
            "The em_x11_fork component carries no kernel source "
            "(${kernel_source}). native/CMakeLists.txt sets it.")
    endif()

    set(work "${CMAKE_CURRENT_BINARY_DIR}/${target}.forkpass")
    set(bitcodes)
    set(commands COMMAND "${CMAKE_COMMAND}" -E make_directory "${work}")
    # The transformed object is a function of the pass source, so an edited
    # pass has to run again over every target. The plugin binary cannot be a
    # file dependency here, because a custom target produces it and the
    # Makefile generator has no rule for that path.
    set(depends "${kernel_source}" "${EM_X11_FORK_PLUGIN_SOURCE}")

    set(sources "${kernel_source}" ${ARGN})
    foreach(source ${sources})
        get_filename_component(source_absolute "${source}" ABSOLUTE)
        get_filename_component(kernel_absolute "${kernel_source}" ABSOLUTE)
        # A caller that still names the kernel would add it twice, and the
        # second copy would redefine every symbol in the merged module.
        if(NOT source_absolute STREQUAL kernel_absolute)
            list(APPEND program_sources "${source_absolute}")
        endif()
    endforeach()

    foreach(source ${program_sources} ${kernel_source})
        get_filename_component(source_name "${source}" NAME_WE)
        # The kernel and the program can share a name, so the kernel gets its
        # own prefix.
        if(source STREQUAL kernel_source)
            set(bitcode "${work}/kernel_${source_name}.bc")
        else()
            set(bitcode "${work}/${source_name}.bc")
        endif()
        list(APPEND commands
            COMMAND ${CMAKE_C_COMPILER} -emit-llvm -c "${source}"
                    "-I${CMAKE_SOURCE_DIR}/native/include" -o "${bitcode}")
        list(APPEND bitcodes "${bitcode}")
        list(APPEND depends "${source}")
    endforeach()

    set(merged "${work}/merged.bc")
    set(transformed "${work}/transformed.bc")
    set(object "${work}/${target}${CMAKE_C_OUTPUT_EXTENSION}")

    add_custom_command(
        OUTPUT "${object}"
        ${commands}
        COMMAND "${EM_X11_FORK_LLVM_LINK}" ${bitcodes} -o "${merged}"
        COMMAND "${EM_X11_FORK_OPT}"
                "--load-pass-plugin=${EM_X11_FORK_PLUGIN}"
                --passes=forkable-coroutinize "${merged}" -o "${transformed}"
        COMMAND ${CMAKE_C_COMPILER} -c "${transformed}" -o "${object}"
        DEPENDS ${depends}
        COMMENT "Fork pass over ${target}"
        VERBATIM)

    add_dependencies(${target} em_x11_fork_pass)
    target_sources(${target} PRIVATE "${object}")
endfunction()
