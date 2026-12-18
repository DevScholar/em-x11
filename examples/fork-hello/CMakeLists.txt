# fork-hello is the reference target for the fork pass. The fork source goes
# through cmake/em_x11_fork_pass.cmake as one module; the kernel comes from the
# library (native/em_x11/fork_kernel.c) and the helper adds it, so the demo
# names only its own source. The link is the stock em_x11_finalize_demo path.

add_executable(fork-hello hello.c)
em_x11_add_fork_source(fork-hello
    ${CMAKE_CURRENT_SOURCE_DIR}/fork_program.c)

em_x11_finalize_demo(fork-hello
    EXPORT_NAME createForkHelloModule
    LIBS Xaw Xmu Xt Xpm Xext X11
)

target_compile_options(fork-hello PRIVATE ${EM_X11_WARN_FLAGS})
