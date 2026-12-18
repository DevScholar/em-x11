// The fork half of the fork-hello demo. It stays free of X11 so the same
// source also builds in a headless check.
//
// The pass turns process_main into a coroutine, replaces hwjs_fork with a
// suspend and reads the result from the kernel after the resume. The kernel
// schedules the frames and copies the image, so the two processes return from
// one call.

extern int hwjs_fork(void);
extern int hwjs_kernel_run(void *root);
extern int hwjs_kernel_exit(int pid);
extern void *process_main_coro(int initial) __asm__("process_main.coro");

static int demo_counter = 0;

int process_main(int initial) {
  demo_counter = initial;
  int pid = hwjs_fork();
  if (pid == 0) {
    demo_counter += 1;
    return demo_counter;
  }
  demo_counter += 2;
  return demo_counter;
}

// The parent exit code and the child exit code packed as parent * 10000 + child.
int em_x11_fork_demo(void) {
  void *root = process_main_coro(10);
  int parent = hwjs_kernel_run(root);
  int child = hwjs_kernel_exit(2);
  return parent * 10000 + child;
}
