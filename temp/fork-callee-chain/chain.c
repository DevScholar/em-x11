// A plain C function that calls another plain C function, whose ramp does not
// suspend before the call.
//
// prog_chain calls middle, middle calls inner, and only inner reaches fork. No
// file carries a suspend marker, so every suspend point comes from the libc
// calls. The result is 7 * 10 + 1 = 71 when the value travels back through both
// callers.

#include <sys/wait.h>
#include <unistd.h>

extern void microkernel_init(void);
extern int microkernel_run(void *root);
extern void *prog_chain_coro(int initial) __asm__("prog_chain.coro");

static int inner(void) {
  int child = fork();
  if (child == 0) {
    return 5;
  }
  int status = 0;
  waitpid(child, &status, 0);
  return 7;
}

static int middle(void) { return inner(); }

int prog_chain(int initial) {
  int value = middle();
  return value * 10 + 1;
}

int em_x11_chain_start(void) {
  microkernel_init();
  void *root = prog_chain_coro(0);
  return microkernel_run(root);
}
