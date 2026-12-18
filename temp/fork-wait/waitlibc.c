// The libc entry points instead of hand written declarations.
//
// wait(NULL), waitpid(pid, &status, 0) and waitpid with WNOHANG all reach the
// kernel wait slot through the pass, which rewrites the calls in the same way
// it rewrites forkable_waitpid.

#include <stddef.h>
#include <sys/wait.h>

extern int forkable_fork(void);
extern int forkable_kernel_run(void *root);
extern void forkable_suspend(void);
extern void *libc_wait_coro(int initial) __asm__("libc_wait.coro");
extern void *libc_waitpid_coro(int initial) __asm__("libc_waitpid.coro");
extern void *libc_nohang_coro(int initial) __asm__("libc_nohang.coro");

// wait(NULL) reaps any child and asks for no status.
int libc_wait(int initial) {
  int pid = forkable_fork();
  if (pid == 0) {
    for (int step = 0; step < 2; step++) {
      forkable_suspend();
    }
    return 3;
  }
  int reaped = wait(NULL);
  return (reaped == pid ? 100 : 0) + reaped + initial;
}

// The blocking form with an explicit target and a status pointer.
int libc_waitpid(int initial) {
  int pid = forkable_fork();
  if (pid == 0) {
    for (int step = 0; step < 2; step++) {
      forkable_suspend();
    }
    return 5;
  }
  int status = -1;
  int reaped = waitpid(pid, &status, 0);
  return (reaped == pid ? 100 : 0) + ((status >> 8) & 0xff) + initial;
}

// The poll reports zero while the child is parked, then the blocking call on
// the same pid reaps status 6.
int libc_nohang(int initial) {
  int pid = forkable_fork();
  if (pid == 0) {
    for (int step = 0; step < 3; step++) {
      forkable_suspend();
    }
    return 6;
  }
  int status = -1;
  int polled = waitpid(pid, &status, WNOHANG);
  int reaped = waitpid(pid, &status, 0);
  return (polled == 0 ? 100 : 0) + reaped * 10 + ((status >> 8) & 0xff) + initial;
}

int em_x11_libc_wait(void) {
  void *root = libc_wait_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_libc_waitpid(void) {
  void *root = libc_waitpid_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_libc_nohang(void) {
  void *root = libc_nohang_coro(0);
  return forkable_kernel_run(root);
}
