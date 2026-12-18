// The parent side of an exec that starts the new program in a second wasm
// instance, written with the standard calls from `<unistd.h>`.
//
// The program calls `fork()` and `execve()` like any Unix program. The pass
// rewrites both calls into kernel requests, so the explicit markers stay as the
// low level interface and the standard names work on top of them.
//
// prog_a dirties its data segment, forks, and the child execs `/bin/prog_b`
// with its own arguments and environment. The kernel copies the strings out of
// this image, the host starts the second instance, and the parent reaps the
// child with the standard `waitpid`.
//
// The parent reports its own counter in the hundreds digit and the child exit
// code in the tens and units. The counter is 11 in this instance and 0 in the
// new one, so the parent reports 11 * 100 + 2 * 10 + 231 = 1351. The child
// builds 231 from its start state, which is the path length 11, the argument
// lengths 6 and 5, the environment length 9, and the base 200.

#include <stddef.h>
#include <sys/wait.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern int forkable_kernel_resume(void);
extern int forkable_kernel_run_status(void);
extern void forkable_kernel_complete_exec(int code);
extern void *prog_a_coro(int initial) __asm__("prog_a.coro");

static char exec_path[] = "/bin/prog_b";
static char *exec_arguments[] = {"prog_b", "alpha", 0};
static char *exec_environment[] = {"MODE=test", 0};
static int program_counter = 0;

int prog_a(int initial) {
  program_counter = 11;
  int pid = fork();
  if (pid == 0) {
    execve(exec_path, exec_arguments, exec_environment);
    return 99;
  }
  int status = -1;
  int reaped = waitpid(pid, &status, 0);
  return program_counter * 100 + reaped * 10 + ((status >> 8) & 0xff) + initial;
}

// The host drives the parent in two calls. The first runs until the child asks
// for another instance, the second continues after the host has the exit code.
int em_x11_exec_start(void) {
  forkable_kernel_init();
  void *root = prog_a_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_exec_status(void) { return forkable_kernel_run_status(); }

int em_x11_exec_finish(int code) {
  forkable_kernel_complete_exec(code);
  return forkable_kernel_resume();
}
