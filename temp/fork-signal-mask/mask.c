// sigaction, sigprocmask and a signal that waits for the mask to lift.
//
// The parent installs a SIGUSR1 handler through sigaction and blocks SIGUSR1
// with sigprocmask. The child sends SIGUSR1 to the parent and writes one byte
// into a pipe. The parent reads the byte without being interrupted, because the
// signal is still masked, then unblocks the signal and reads again. The pending
// signal is delivered at the next kernel turn, the handler runs, and the read
// reports minus one with EINTR.
//
// The result packs the install probe, the mask probe, the read before the
// unblock, the unblock probe, the interrupted read and the child exit code,
// which is 1 * 100000 + 1 * 10000 + 1 * 1000 + 1 * 100 + 1 * 10 + 5 = 111115.

#include <errno.h>
#include <signal.h>
#include <stddef.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern void forkable_suspend(void);
extern void *prog_mask_coro(int initial) __asm__("prog_mask.coro");

static int handler_hits;
static int data_pipe[2];

static void on_user_signal(int number) {
  (void)number;
  handler_hits++;
}

int prog_mask(int initial) {
  forkable_suspend();
  if (pipe(data_pipe) != 0) {
    return -1;
  }

  struct sigaction action;
  memset(&action, 0, sizeof action);
  action.sa_handler = on_user_signal;
  sigemptyset(&action.sa_mask);
  struct sigaction previous;
  int installed = sigaction(SIGUSR1, &action, &previous) == 0 &&
                  previous.sa_handler == SIG_DFL
                      ? 1
                      : 0;

  sigset_t blocked;
  sigemptyset(&blocked);
  sigaddset(&blocked, SIGUSR1);
  int masked = 1;
  sigset_t read_back;
  sigemptyset(&read_back);
  if (sigprocmask(SIG_BLOCK, &blocked, &read_back) != 0 ||
      sigismember(&read_back, SIGUSR1) != 0) {
    masked = 0;
  }

  int pid = fork();
  if (pid == 0) {
    close(data_pipe[0]);
    // The first process is pid 1 in this kernel, so a child can reach it.
    kill(1, SIGUSR1);
    write(data_pipe[1], "x", 1);
    close(data_pipe[1]);
    return 5;
  }
  close(data_pipe[1]);

  char first_byte = 0;
  int before = read(data_pipe[0], &first_byte, 1) == 1 && handler_hits == 0 ? 1 : 0;

  int unmasked = sigprocmask(SIG_UNBLOCK, &blocked, 0) == 0 ? 1 : 0;

  char second_byte = 0;
  int second = read(data_pipe[0], &second_byte, 1);
  int interrupted = second == -1 && errno == EINTR && handler_hits == 1 ? 1 : 0;

  close(data_pipe[0]);
  int status = 0;
  int reaped = waitpid(pid, &status, 0);
  int child_status = reaped == pid ? (status >> 8) & 0xff : 0;
  return installed * 100000 + masked * 10000 + before * 1000 + unmasked * 100 +
         interrupted * 10 + child_status;
}

int em_x11_mask_start(void) {
  forkable_kernel_init();
  void *root = prog_mask_coro(0);
  return forkable_kernel_run(root);
}
