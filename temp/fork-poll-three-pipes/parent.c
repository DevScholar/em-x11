// Parent side of the two pipes demo.
//
// The parent makes three pipes. The new program reads fd 0 from the second, writes
// fd 1 into the first and reads fd 9 from the third. The parent keeps the read end
// of the first so it can drain the writer, and the write ends of the other two so
// neither reader sees an end of stream. The parent reports the exit code of the new program.

#include <stddef.h>
#include <sys/wait.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern int forkable_kernel_resume(void);
extern int forkable_kernel_run_status(void);
extern void forkable_kernel_complete_exec(int code);
extern void forkable_suspend(void);
extern void *prog_three_p_coro(int initial) __asm__("prog_three_p.coro");

static char child_path[] = "/bin/prog_b";
static char *child_arguments[] = {"prog_b", 0};
static char *child_environment[] = {"MODE=twopipes", 0};
static int write_pipe[2];
static int read_pipe[2];
static int third_pipe[2];

int prog_three_p(int initial) {
  forkable_suspend();
  if (pipe(write_pipe) != 0 || pipe(read_pipe) != 0 ||
      pipe(third_pipe) != 0) {
    return -1;
  }
  int pid = fork();
  if (pid == 0) {
    // Two pipes, one read end each, so the new program parks on two different
    // tokens and one poll answer has to wake both.
    dup2(read_pipe[0], 0);
    dup2(write_pipe[1], 1);
    dup2(third_pipe[0], 9);
    close(read_pipe[0]);
    close(read_pipe[1]);
    close(write_pipe[0]);
    close(write_pipe[1]);
    close(third_pipe[0]);
    close(third_pipe[1]);
    execve(child_path, child_arguments, child_environment);
    return 99;
  }
  close(read_pipe[0]);
  close(write_pipe[1]);
  close(third_pipe[0]);
  int status = 0;
  int reaped = waitpid(pid, &status, 0);
  return reaped == pid ? (status >> 8) & 0xff : 0;
}

int em_x11_three_p_start(void) {
  forkable_kernel_init();
  void *root = prog_three_p_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_three_p_status(void) { return forkable_kernel_run_status(); }

int em_x11_three_p_resume(void) { return forkable_kernel_resume(); }

int em_x11_three_p_finish(int code) {
  forkable_kernel_complete_exec(code);
  return forkable_kernel_resume();
}
