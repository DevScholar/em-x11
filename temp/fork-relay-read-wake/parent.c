// Parent side of the relay read wake demo.
//
// The parent makes a pipe and forks a child that execs the new program with fd 0
// on the read end. The parent keeps the write end open and never writes, so the
// host can put bytes into the pipe when it decides to. The parent reports the
// exit code of the new program.

#include <stddef.h>
#include <sys/wait.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern int forkable_kernel_resume(void);
extern int forkable_kernel_run_status(void);
extern void forkable_kernel_complete_exec(int code);
extern void forkable_suspend(void);
extern void *prog_read_coro(int initial) __asm__("prog_read.coro");

static char child_path[] = "/bin/prog_b";
static char *child_arguments[] = {"prog_b", 0};
static char *child_environment[] = {"MODE=relayread", 0};
static int input_pipe[2];

int prog_read(int initial) {
  forkable_suspend();
  if (pipe(input_pipe) != 0) {
    return -1;
  }
  int pid = fork();
  if (pid == 0) {
    dup2(input_pipe[0], 0);
    close(input_pipe[0]);
    close(input_pipe[1]);
    execve(child_path, child_arguments, child_environment);
    return 99;
  }
  // The write end stays open here, so the pipe has a writer and the new program
  // blocks instead of reading an end of stream.
  int status = 0;
  int reaped = waitpid(pid, &status, 0);
  close(input_pipe[1]);
  return reaped == pid ? (status >> 8) & 0xff : 0;
}

int em_x11_read_start(void) {
  forkable_kernel_init();
  void *root = prog_read_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_read_status(void) { return forkable_kernel_run_status(); }

int em_x11_read_resume(void) { return forkable_kernel_resume(); }

int em_x11_read_finish(int code) {
  forkable_kernel_complete_exec(code);
  return forkable_kernel_resume();
}
