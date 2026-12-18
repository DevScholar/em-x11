// Both mechanisms in one call chain. Each frame function calls the JSPI leaf
// itself, once after the fork and once before it. The JSPI park unwinds the
// kernel turn, and the kernel picks up where it left off.

#include <emscripten.h>

extern int forkable_fork(void);
extern int forkable_kernel_run(void *root);
extern int forkable_kernel_exit(int pid);
extern void *fork_then_jspi_coro(int initial) __asm__("fork_then_jspi.coro");
extern void *jspi_then_fork_coro(int initial) __asm__("jspi_then_fork.coro");

static int chain_counter = 0;

int jspi_pause(int value) {
  emscripten_sleep(1);
  return value + 1;
}

// Fork first, then park through JSPI inside the same frame function.
int fork_then_jspi(int initial) {
  chain_counter = initial;
  int pid = forkable_fork();
  int resumed = jspi_pause(chain_counter);
  if (pid == 0) {
    chain_counter = resumed + 1;
    return chain_counter;
  }
  chain_counter = resumed + 2;
  return chain_counter;
}

// Park through JSPI first, then fork once the sleep returned.
int jspi_then_fork(int initial) {
  chain_counter = initial;
  int warmed = jspi_pause(chain_counter);
  int pid = forkable_fork();
  if (pid == 0) {
    chain_counter = warmed + 3;
    return chain_counter;
  }
  chain_counter = warmed + 4;
  return chain_counter;
}

// Parent and child exit codes packed as parent * 100 + child.
int em_x11_chain_fork_then_jspi(void) {
  void *root = fork_then_jspi_coro(10);
  int parent = forkable_kernel_run(root);
  int child = forkable_kernel_exit(2);
  return parent * 100 + child;
}

int em_x11_chain_jspi_then_fork(void) {
  void *root = jspi_then_fork_coro(20);
  int parent = forkable_kernel_run(root);
  int child = forkable_kernel_exit(2);
  return parent * 100 + child;
}
