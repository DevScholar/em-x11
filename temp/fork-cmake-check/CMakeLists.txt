# Headless check for the fork pass integration. It includes the same
# cmake/em_x11_fork_pass.cmake the real build uses and compiles the same
# fork_program.c the fork-hello demo compiles, without the X11 link.
cmake_minimum_required(VERSION 3.20)
project(fork-hello-check C)

set(CMAKE_C_STANDARD 11)
include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/em_x11_fork_pass.cmake)

add_executable(fork-check main.c)
em_x11_add_fork_source(fork-check
    ${CMAKE_CURRENT_LIST_DIR}/../../examples/fork-hello/fork_program.c
    ${EM_X11_FORK_KERNEL})
