# em-x11 CMake config — installed alongside the port so downstream
# projects can use find_package(em_x11).  Pattern matches SDL2's
# sdl2-config.cmake.
#
# Usage:
#   find_package(em_x11 REQUIRED)
#   add_executable(myapp main.c)
#   target_link_libraries(myapp PRIVATE em_x11::em_x11)
#
# The fork capability is exported as em_x11::fork. It carries the kernel source
# and the pass plugin the library builds, because a fork target has to run the
# pass over its own sources before the link. The pass pipeline itself lives in
# cmake/em_x11_fork_pass.cmake of the em-x11 tree, at
# ${EM_X11_SRC}/cmake, and its helper adds the kernel for the caller.

set(EM_X11_INCLUDE_DIRS "${EMSCRIPTEN_SYSROOT}/include")
set(EM_X11_LIBRARIES "-sUSE_EM_X11")

if(NOT TARGET em_x11::em_x11)
  add_library(em_x11::em_x11 INTERFACE IMPORTED)
  set_target_properties(em_x11::em_x11 PROPERTIES
    INTERFACE_INCLUDE_DIRECTORIES "${EM_X11_INCLUDE_DIRS}"
    INTERFACE_COMPILE_OPTIONS "-sUSE_EM_X11"
    INTERFACE_LINK_LIBRARIES "-sUSE_EM_X11")

  add_library(em_x11::em-x11-static INTERFACE IMPORTED)
  set_target_properties(em_x11::em-x11-static PROPERTIES
    INTERFACE_INCLUDE_DIRECTORIES "${EM_X11_INCLUDE_DIRS}"
    INTERFACE_COMPILE_OPTIONS "-sUSE_EM_X11"
    INTERFACE_LINK_LIBRARIES "-sUSE_EM_X11")
endif()

# Fork capability. EM_X11_SRC is the checkout the library was built from; the
# port script uses the same variable.
set(EM_X11_SRC "${EM_X11_SRC}" CACHE PATH
    "em-x11 checkout that holds the fork kernel and the pass plugin")
if(NOT EM_X11_SRC AND DEFINED ENV{EM_X11_SRC})
  set(EM_X11_SRC "$ENV{EM_X11_SRC}")
endif()

set(EM_X11_FORK_KERNEL_SOURCE "")
set(EM_X11_FORK_PLUGIN "")
set(EM_X11_FORK_PASS_MODULE "")
if(EM_X11_SRC)
  set(EM_X11_FORK_KERNEL_SOURCE
      "${EM_X11_SRC}/native/em_x11/fork_kernel.c")
  set(EM_X11_FORK_PLUGIN
      "${EM_X11_SRC}/build/fork-pass/forkable_coroutinize.so")
  set(EM_X11_FORK_PASS_MODULE
      "${EM_X11_SRC}/cmake/em_x11_fork_pass.cmake")
endif()

if(NOT TARGET em_x11::fork)
  add_library(em_x11::fork INTERFACE IMPORTED)
  set_target_properties(em_x11::fork PROPERTIES
    EM_X11_FORK_KERNEL_SOURCE "${EM_X11_FORK_KERNEL_SOURCE}"
    INTERFACE_INCLUDE_DIRECTORIES "${EM_X11_INCLUDE_DIRS}"
    INTERFACE_LINK_LIBRARIES "em_x11::em_x11")
endif()
