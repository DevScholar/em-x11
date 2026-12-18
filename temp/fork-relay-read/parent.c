// A read on an inherited descriptor in the second instance.
//
// The parent writes five bytes into a pipe, forks, and the child moves the read
// end to descriptor 0 and execs. The new program reads descriptor 0, which is a
// relay back to the pipe in the first instance, then reads again and gets zero
// because both write ends are closed. The parent reaps the child and returns
// the pid and the exit code. The child returns 5 * 10 + 1 = 51, so the parent
// returns 2 * 100 + 51 = 251.

#include <stddef.h>
#include <sys/wait.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern int forkable_kernel_resume(void);
extern int forkable_kernel_run_status(void);
extern void forkable_kernel_complete_exec(int code);
extern void forkable_suspend(void);
extern void *prog_reader_coro(int initial) __asm__("prog_reader.coro");

static char reader_path[] = "/bin/reader";
static char *reader_arguments[] = {"reader", 0};
static char *reader_environment[] = {"MODE=relay", 0};
static int data_pipe[2];
static char message[6] = "relay";

int prog_reader(int initial) {
  forkable_suspend();
  if (pipe(data_pipe) != 0) {
    return -1;
  }
  if (write(data_pipe[1], message, 5) != 5) {
    return -1;
  }
  // The write end is closed before the fork, so the pipe is a finished stream
  // by the time the new program reads it.
  close(data_pipe[1]);
  int pid = fork();
  if (pid == 0) {
    if (dup2(data_pipe[0], 0) != 0) {
      return 90;
    }
    close(data_pipe[0]);
    execve(reader_path, reader_arguments, reader_environment);
    return 91;
  }
  close(data_pipe[0]);
  int status = 0;
  int reaped = waitpid(pid, &status, 0);
  return reaped * 100 + ((status >> 8) & 0xff);
}

int em_x11_relay_start(void) {
  forkable_kernel_init();
  void *root = prog_reader_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_relay_status(void) { return forkable_kernel_run_status(); }

int em_x11_relay_finish(int code) {
  forkable_kernel_complete_exec(code);
  return forkable_kernel_resume();
}
