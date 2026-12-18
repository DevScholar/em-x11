// A forked child returns the result of a suspendable helper that writes.
//
// The helper parks on a descriptor request, so the frame it creates needs to be
// scheduled before the child continues. The bug this case reproduces is a child
// that exits zero without running the helper, because the kernel completed the
// write request without pushing the new child frame.

#include <stddef.h>
#include <sys/wait.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern void forkable_suspend(void);
extern void *prog_helper_coro(int initial) __asm__("prog_helper.coro");

static int data_pipe[2];
static char read_buffer[4];

int child_writes(void) {
  int written = write(data_pipe[1], "abc", 3);
  close(data_pipe[1]);
  return 120 + written;
}

int prog_helper(int initial) {
  forkable_suspend();
  if (pipe(data_pipe) != 0) {
    return -1;
  }
  int pid = fork();
  if (pid == 0) {
    close(data_pipe[0]);
    return child_writes();
  }
  close(data_pipe[1]);
  int got = read(data_pipe[0], read_buffer, sizeof read_buffer);
  close(data_pipe[0]);
  int status = 0;
  int reaped = waitpid(pid, &status, 0);
  return got * 100 + reaped * 10 + ((status >> 8) & 0xff);
}

int em_x11_helper_start(void) {
  forkable_kernel_init();
  void *root = prog_helper_coro(0);
  return forkable_kernel_run(root);
}
