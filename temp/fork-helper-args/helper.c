// A suspendable helper with arguments that forks inside itself.
//
// The helper takes an int, a pointer to a caller local and a second int. It
// makes a pipe and forks while its own body is still the first thing the caller
// waits on. The child frame has to be on the shadow stack before the fork copy,
// so both processes carry the helper frame and the caller only continues once
// the helper has reported its result.
//
// The helper returns 20 + 1 for the reaped child and writes the byte count
// through the pointer, so the caller returns 21 * 100 + 1 = 2101.

#include <stddef.h>
#include <sys/wait.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern void forkable_suspend(void);
extern void *prog_helper_coro(int initial) __asm__("prog_helper.coro");

static int helper_fork(int base, int *slot, int marker) {
  int fds[2];
  if (pipe(fds) != 0) {
    return -1;
  }
  int pid = fork();
  if (pid == 0) {
    close(fds[0]);
    write(fds[1], &marker, 0);
    write(fds[1], "z", 1);
    close(fds[1]);
    return 7;
  }
  close(fds[1]);
  char byte = 0;
  int got = read(fds[0], &byte, 1);
  close(fds[0]);
  int status = 0;
  int reaped = waitpid(pid, &status, 0) > 0 ? 1 : 0;
  *slot = got;
  return base + reaped;
}

int prog_helper(int initial) {
  forkable_suspend();
  int slot = 0;
  int value = helper_fork(20, &slot, 3);
  return value * 100 + slot;
}

int em_x11_helper_start(void) {
  forkable_kernel_init();
  void *root = prog_helper_coro(0);
  return forkable_kernel_run(root);
}
