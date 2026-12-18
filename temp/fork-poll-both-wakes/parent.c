// Parent side of the both wakes demo.
//
// The parent makes one pipe and hands both ends to the new program, the read end
// as fd 0 and the write end as fd 1. Both descriptors are relayed, so one pipe
// carries a parked reader and a parked writer in the second instance. The parent
// reports the exit code of the new program.

#include <stddef.h>
#include <sys/wait.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern int forkable_kernel_resume(void);
extern int forkable_kernel_run_status(void);
extern void forkable_kernel_complete_exec(int code);
extern void forkable_suspend(void);
extern void *prog_both_coro(int initial) __asm__("prog_both.coro");

static char child_path[] = "/bin/prog_b";
static char *child_arguments[] = {"prog_b", 0};
static char *child_environment[] = {"MODE=both", 0};
static int shared_pipe[2];

int prog_both(int initial) {
  forkable_suspend();
  if (pipe(shared_pipe) != 0) {
    return -1;
  }
  int pid = fork();
  if (pid == 0) {
    dup2(shared_pipe[0], 0);
    dup2(shared_pipe[1], 1);
    close(shared_pipe[0]);
    close(shared_pipe[1]);
    execve(child_path, child_arguments, child_environment);
    return 99;
  }
  close(shared_pipe[0]);
  close(shared_pipe[1]);
  int status = 0;
  int reaped = waitpid(pid, &status, 0);
  return reaped == pid ? (status >> 8) & 0xff : 0;
}

int em_x11_both_start(void) {
  forkable_kernel_init();
  void *root = prog_both_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_both_status(void) { return forkable_kernel_run_status(); }

int em_x11_both_resume(void) { return forkable_kernel_resume(); }

int em_x11_both_finish(int code) {
  forkable_kernel_complete_exec(code);
  return forkable_kernel_resume();
}
