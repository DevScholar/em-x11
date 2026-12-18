# Optional fork pass integration.
#
# The hwjs fork pass is a whole module IR transform. It cannot run through
# -fpass-plugin here, because the demo links static archives that the compile
# stage never sees. Instead the named sources are compiled to bitcode, linked
# into one module, transformed, and compiled back to an object that the normal
# emcc link picks up. The fork kernel has to be one of the sources, because the
# pass reads the shared section and the private section out of the module.
#
#   include(em_x11_fork_pass)
#   em_x11_add_fork_source(hello src/fork_program.c ${EM_X11_FORK_KERNEL})
#
# The pass binary is built from tools/fork-pass with build_pass.sh. It is tied
# to the LLVM release that hosts it, so the opt path is a cache variable and
# not a guess.

option(EM_X11_FORK_PASS "Run the hwjs fork pass over demo sources" OFF)

set(EM_X11_FORK_PLUGIN
    "${CMAKE_SOURCE_DIR}/tools/fork-pass/hwjs_coroutinize.so"
    CACHE FILEPATH "Pass plugin built by tools/fork-pass/build_pass.sh")
set(EM_X11_FORK_OPT
    ""
    CACHE FILEPATH "opt binary that loads the pass plugin")
set(EM_X11_FORK_KERNEL
    "${CMAKE_SOURCE_DIR}/tools/fork-pass/kernel.c"
    CACHE FILEPATH "Fork kernel that owns the process table and the image store")

# em_x11_add_fork_source(<target> <source> [<source>...])
#
# Adds the sources to <target> as one transformed object. The build fails early
# when the option is off, so a plain build never depends on the pass binary.
function(em_x11_add_fork_source target)
    if(NOT EM_X11_FORK_PASS)
        message(FATAL_ERROR
            "em_x11_add_fork_source(${target}) needs -DEM_X11_FORK_PASS=ON")
    endif()
    if(NOT EXISTS "${EM_X11_FORK_PLUGIN}")
        message(FATAL_ERROR
            "Fork pass plugin not found at ${EM_X11_FORK_PLUGIN}. "
            "Run tools/fork-pass/build_pass.sh first.")
    endif()
    if(NOT EM_X11_FORK_OPT)
        message(FATAL_ERROR
            "Set -DEM_X11_FORK_OPT to the opt binary that loads the pass plugin. "
            "It must be built against the same LLVM as the plugin.")
    endif()
    get_filename_component(opt_directory "${EM_X11_FORK_OPT}" DIRECTORY)
    set(llvm_link "${opt_directory}/llvm-link")
    if(NOT EXISTS "${llvm_link}")
        message(FATAL_ERROR "llvm-link not found next to ${EM_X11_FORK_OPT}")
    endif()

    set(work "${CMAKE_CURRENT_BINARY_DIR}/${target}.forkpass")
    set(bitcodes)
    set(commands COMMAND "${CMAKE_COMMAND}" -E make_directory "${work}")
    set(depends "${EM_X11_FORK_PLUGIN}")
    foreach(source ${ARGN})
        get_filename_component(source_name "${source}" NAME_WE)
        set(bitcode "${work}/${source_name}.bc")
        list(APPEND commands
            COMMAND ${CMAKE_C_COMPILER} -emit-llvm -c "${source}" -o "${bitcode}")
        list(APPEND bitcodes "${bitcode}")
        list(APPEND depends "${source}")
    endforeach()

    set(merged "${work}/merged.bc")
    set(transformed "${work}/transformed.bc")
    set(object "${work}/${target}${CMAKE_C_OUTPUT_EXTENSION}")

    add_custom_command(
        OUTPUT "${object}"
        ${commands}
        COMMAND "${llvm_link}" ${bitcodes} -o "${merged}"
        COMMAND "${EM_X11_FORK_OPT}" --load-pass-plugin=${EM_X11_FORK_PLUGIN}
                --passes=hwjs-coroutinize "${merged}" -o "${transformed}"
        COMMAND ${CMAKE_C_COMPILER} -c "${transformed}" -o "${object}"
        DEPENDS ${depends}
        COMMENT "Fork pass over ${target}"
        VERBATIM)

    target_sources(${target} PRIVATE "${object}")
endfunction()
