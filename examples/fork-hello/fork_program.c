// The fork half of the fork-hello demo. It stays free of X11 so the same
// source also builds in a headless check.
//
// The pass turns process_main into a coroutine, replaces forkable_fork with a
// suspend and reads the result from the kernel after the resume. The kernel
// schedules the frames and copies the image, so the two processes return from
// one call. After the fork each process calls a wait bridge that lives in the
// window source and blocks in XNextEvent, which parks through JSPI. The kernel
// turn stays inside that park and continues when the click arrives.

extern int forkable_fork(void);
extern int forkable_kernel_run(void *root);
extern int forkable_kernel_exit(int pid);
extern int em_x11_demo_wait_for_click(int is_child);
extern void *process_main_coro(int initial) __asm__("process_main.coro");

static int demo_counter = 0;

int process_main(int initial) {
  demo_counter = initial;
  int pid = forkable_fork();
  if (pid == 0) {
    demo_counter += 1;
  } else {
    demo_counter += 2;
  }

  // Real input, not a hand written sleep. Each process waits for its own
  // click inside the kernel turn that resumed its frame.
  int clicks = em_x11_demo_wait_for_click(pid == 0);
  demo_counter += clicks * 10;
  return demo_counter;
}

// The parent exit code and the child exit code packed as parent * 10000 + child.
int em_x11_fork_demo(void) {
  void *root = process_main_coro(10);
  int parent = forkable_kernel_run(root);
  int child = forkable_kernel_exit(2);
  return parent * 10000 + child;
}
