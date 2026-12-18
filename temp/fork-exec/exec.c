// A minimal execve inside one module.
//
// prog_a dirties its data segment and forks. The child asks the kernel to
// replace its image with the pristine one and start prog_b there, so prog_b
// runs with the data segment its own initializers describe. The parent keeps
// running prog_a and reaps the child through waitpid.
//
// The counter is the measurement on both sides. The pristine value is 0,
// prog_a writes 11 before the fork, and prog_b adds 7. A child that keeps the
// parent's data segment would exit 218 instead of 207. The parent reports its
// own counter in the hundreds digit, so a parent whose image was replaced would
// report 327 instead of 1327.

#include <stddef.h>
#include <sys/wait.h>

extern int forkable_fork(void);
extern int forkable_execve(void *(*entry)(int));
extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern int forkable_kernel_debug_execs(void);
extern void forkable_suspend(void);
extern void *prog_a_coro(int initial) __asm__("prog_a.coro");
extern void *prog_b_coro(int initial) __asm__("prog_b.coro");

static int program_counter = 0;

// The replacement program. The suspend marker makes the pass turn it into a
// coroutine, so the kernel can start it as a fresh frame after the exec.
int prog_b(int initial) {
  forkable_suspend();
  program_counter += 7;
  return 200 + program_counter + initial;
}

int prog_a(int initial) {
  program_counter = 11;
  int pid = forkable_fork();
  if (pid == 0) {
    forkable_execve(prog_b_coro);
    return 99;
  }
  int status = -1;
  int reaped = waitpid(pid, &status, 0);
  return program_counter * 100 + reaped * 10 + ((status >> 8) & 0xff) + initial;
}

int em_x11_exec_demo(void) {
  void *root = prog_a_coro(0);
  return forkable_kernel_run(root);
}
