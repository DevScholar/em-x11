// Parent side of the two pipes demo.
//
// The parent makes five pipes and hands the read end of the last one to the new
// program on fd 0. It keeps that pipe's write end so it can put a byte in later. The parent reports the exit code of the new program.

#include <stddef.h>
#include <sys/wait.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern int forkable_kernel_resume(void);
extern int forkable_kernel_run_status(void);
extern void forkable_kernel_complete_exec(int code);
extern void forkable_suspend(void);
extern void *prog_two_s_coro(int initial) __asm__("prog_two_s.coro");

static char child_path[] = "/bin/prog_b";
static char *child_arguments[] = {"prog_b", 0};
static char *child_environment[] = {"MODE=twopipes", 0};
// Five pipes so the pipe the new program reads from has index four, which the
// old four bit field could not name.
static int filler_pipes[4][2];
static int read_pipe[2];

int prog_two_s(int initial) {
  forkable_suspend();
  for (int index = 0; index < 4; index++) {
    if (pipe(filler_pipes[index]) != 0) {
      return -1;
    }
  }
  if (pipe(read_pipe) != 0) {
    return -1;
  }
  int pid = fork();
  if (pid == 0) {
    // Two pipes, one read end each, so the new program parks on two different
    // tokens and one poll answer has to wake both.
    dup2(read_pipe[0], 0);
    close(read_pipe[0]);
    close(read_pipe[1]);
    // The four filler pipes only exist to move the last pipe to index four, so
    // the new program does not inherit them.
    for (int index = 0; index < 4; index++) {
      close(filler_pipes[index][0]);
      close(filler_pipes[index][1]);
    }
    execve(child_path, child_arguments, child_environment);
    return 99;
  }
  close(read_pipe[0]);
  int status = 0;
  int reaped = waitpid(pid, &status, 0);
  return reaped == pid ? (status >> 8) & 0xff : 0;
}

int em_x11_two_s_start(void) {
  forkable_kernel_init();
  void *root = prog_two_s_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_two_s_status(void) { return forkable_kernel_run_status(); }

int em_x11_two_s_resume(void) { return forkable_kernel_resume(); }

int em_x11_two_s_finish(int code) {
  forkable_kernel_complete_exec(code);
  return forkable_kernel_resume();
}
