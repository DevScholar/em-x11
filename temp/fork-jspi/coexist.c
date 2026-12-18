// One module, two suspension mechanisms.
//
// process_main parks through a copied frame, jspi_count parks through a
// suspending import that unwinds the wasm stack. The pass must transform the
// first and leave the second alone.

#include <emscripten.h>

extern int microkernel_fork(void);
extern int microkernel_run(void *root);
extern int microkernel_exit(int pid);
extern void *process_main_coro(int initial) __asm__("process_main.coro");

static int fork_counter = 0;

int process_main(int initial) {
  fork_counter = initial;
  int pid = microkernel_fork();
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
  int parent = microkernel_run(root);
  int child = microkernel_exit(2);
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
