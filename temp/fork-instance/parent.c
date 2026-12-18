// The parent side of an exec that starts the new program in a second wasm
// instance, selected by a path and given its own arguments.
//
// prog_a dirties its data segment, forks, and the child asks the kernel to run
// the program at `/bin/prog_b` somewhere else. The kernel copies the path, the
// argument strings and the environment strings out of this image, because the
// host cannot follow pointers into this instance. The child frame never
// resumes. The parent waits for the pid it forked and reads the exit code that
// the host brought back from the second instance.
//
// The parent reports its own counter in the hundreds digit and the child exit
// code in the tens and units. The counter is 11 in this instance and 0 in the
// new one, so the parent reports 11 * 100 + 2 * 10 + 231 = 1351. The child
// builds 231 from its start state, which is the path length 11, the argument
// lengths 6 and 5, the environment length 9, and the base 200.

#include <stddef.h>
#include <sys/wait.h>

extern int forkable_fork(void);
extern void forkable_execve_path(const char *path, const char *const *argv,
                                 const char *const *envp);
extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern int forkable_kernel_resume(void);
extern int forkable_kernel_run_status(void);
extern void forkable_kernel_complete_exec(int code);
extern void *prog_a_coro(int initial) __asm__("prog_a.coro");

static const char *exec_path = "/bin/prog_b";
static const char *exec_arguments[] = {"prog_b", "alpha", 0};
static const char *exec_environment[] = {"MODE=test", 0};
static int program_counter = 0;

int prog_a(int initial) {
  program_counter = 11;
  int pid = forkable_fork();
  if (pid == 0) {
    forkable_execve_path(exec_path, exec_arguments, exec_environment);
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
