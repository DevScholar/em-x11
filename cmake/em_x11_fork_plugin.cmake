# Build the fork pass plugin into the build tree, or reuse the copy the last
# build left there.
#
# Run from cmake/em_x11_fork_pass.cmake on every build. The sentinel next to
# the plugin records the LLVM version of opt, the digest of the pass source and
# the compile flags. When all three still match, the plugin is reused as is.
# When one of them changed, the plugin is rebuilt against the opt that was
# found, and the rebuilt plugin has to load before the sentinel is written, so
# a wrong C++ runtime or a broken source stops the build with the loader
# message instead of a stale binary.
#
#   cmake -DPLUGIN=... -DSENTINEL=... -DSOURCE=... -DOPT=... -DHOST_CXX=...
#         -DLLVM_INCLUDE=... -DPLUGIN_FLAGS=... -P em_x11_fork_plugin.cmake

foreach(required PLUGIN SENTINEL SOURCE OPT HOST_CXX LLVM_INCLUDE PLUGIN_FLAGS)
    if(NOT DEFINED ${required})
        message(FATAL_ERROR
            "em_x11_fork_plugin.cmake needs -D${required}=...; it is an "
            "internal script of cmake/em_x11_fork_pass.cmake.")
    endif()
endforeach()

execute_process(
    COMMAND "${OPT}" --version
    OUTPUT_VARIABLE opt_version_output
    ERROR_VARIABLE opt_version_output
    RESULT_VARIABLE opt_version_result)
if(NOT opt_version_result EQUAL 0)
    message(FATAL_ERROR
        "${OPT} --version failed with exit code ${opt_version_result}.\n"
        "${opt_version_output}")
endif()
string(REGEX MATCH "LLVM version [0-9]+\\.[0-9]+\\.[0-9]+[^ \n]*"
       opt_version_line "${opt_version_output}")
if(NOT opt_version_line)
    message(FATAL_ERROR
        "${OPT} did not report an LLVM version in its --version output.\n"
        "${opt_version_output}")
endif()
string(REGEX REPLACE "^LLVM version " "" opt_version "${opt_version_line}")

file(SHA256 "${SOURCE}" source_digest)
set(sentinel_text
    "llvm=${opt_version}\nsource=${source_digest}\nflags=${PLUGIN_FLAGS}\ncompiler=${HOST_CXX}\ninclude=${LLVM_INCLUDE}\n")

set(reuse_plugin FALSE)
if(EXISTS "${PLUGIN}" AND EXISTS "${SENTINEL}")
    file(READ "${SENTINEL}" sentinel_previous)
    if(sentinel_previous STREQUAL sentinel_text)
        set(reuse_plugin TRUE)
    endif()
endif()

if(reuse_plugin)
    message(STATUS
        "Fork pass plugin: reusing ${PLUGIN} for LLVM ${opt_version} (${OPT})")
    return()
endif()

message(STATUS
    "Fork pass plugin: rebuilding for LLVM ${opt_version} (${OPT})")
get_filename_component(plugin_directory "${PLUGIN}" DIRECTORY)
file(MAKE_DIRECTORY "${plugin_directory}")
# The sentinel describes the plugin, so it goes away before the compile. A
# failed build leaves no sentinel and the next build tries again.
file(REMOVE "${SENTINEL}")

separate_arguments(plugin_flags NATIVE_COMMAND "${PLUGIN_FLAGS}")
execute_process(
    COMMAND "${HOST_CXX}" ${plugin_flags} "-I${LLVM_INCLUDE}" -shared
            "${SOURCE}" -o "${PLUGIN}"
    OUTPUT_VARIABLE compile_output
    ERROR_VARIABLE compile_output
    RESULT_VARIABLE compile_result)
if(NOT compile_result EQUAL 0)
    message(FATAL_ERROR
        "The fork pass plugin did not compile with ${HOST_CXX}.\n"
        "${compile_output}")
endif()

# A plugin built against another release or another C++ runtime still links
# and then fails to load. Loading it here turns that into a build error.
set(probe_ir "${plugin_directory}/probe.ll")
set(probe_bitcode "${plugin_directory}/probe.bc")
file(WRITE "${probe_ir}"
     "define void @em_x11_fork_probe() {\n  ret void\n}\n")
execute_process(
    COMMAND "${OPT}" "--load-pass-plugin=${PLUGIN}"
            --passes=forkable-coroutinize "${probe_ir}" -o "${probe_bitcode}"
    OUTPUT_VARIABLE load_output
    ERROR_VARIABLE load_output
    RESULT_VARIABLE load_result)
if(NOT load_result EQUAL 0)
    message(FATAL_ERROR
        "${OPT} could not load the plugin built for LLVM ${opt_version}.\n"
        "The plugin and opt have to come from one LLVM release and use one "
        "C++ runtime. Set -DEM_X11_FORK_HOST_CXX to the compiler that built "
        "opt, or -DEM_X11_FORK_OPT to the tool set that matches these "
        "headers.\n"
        "${load_output}")
endif()

file(WRITE "${SENTINEL}" "${sentinel_text}")
message(STATUS
    "Fork pass plugin: built ${PLUGIN} for LLVM ${opt_version}, sentinel "
    "${SENTINEL}")
