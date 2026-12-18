// One module, two suspension mechanisms.
//
// process_main parks through a copied frame, jspi_count parks through a
// suspending import that unwinds the wasm stack. The pass must transform the
// first and leave the second alone.

#include <emscripten.h>

extern int forkable_fork(void);
extern int forkable_kernel_run(void *root);
extern int forkable_kernel_exit(int pid);
extern void *process_main_coro(int initial) __asm__("process_main.coro");

static int fork_counter = 0;

int process_main(int initial) {
  fork_counter = initial;
  int pid = forkable_fork();
  if (pid == 0) {
    fork_counter += 1;
    return fork_counter;
  }
  fork_counter += 2;
  return fork_counter;
}

// Parent and child exit codes packed as parent * 100 + child.
int em_x11_fork_demo(void) {
  void *root = process_main_coro(10);
  int parent = forkable_kernel_run(root);
  int child = forkable_kernel_exit(2);
  return parent * 100 + child;
}

int jspi_count(int start) {
  int value = start;
  for (int step = 0; step < 3; step++) {
    value += 1;
    emscripten_sleep(1);
  }
  return value;
}
