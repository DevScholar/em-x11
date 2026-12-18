// sigsuspend waits for a signal that the process mask blocks.
//
// The parent installs a SIGUSR1 handler, blocks the signal, and forks a child
// that sends SIGUSR1. The signal is pending but not deliverable. The parent
// then calls sigsuspend with an empty mask, which lets the pending signal
// through. The handler runs, sigsuspend returns minus one with EINTR, and the
// mask from before the call is back, so SIGUSR1 is blocked again.
//
// The result packs the return value, the errno, the handler hit, the restored
// mask and the reaped child, which is
// 1 * 10000 + 1 * 1000 + 1 * 100 + 1 * 10 + 13 = 11123.

#include <errno.h>
#include <signal.h>
#include <stddef.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern void forkable_suspend(void);
extern void *prog_suspend_coro(int initial) __asm__("prog_suspend.coro");

static int handler_hits;
static int data_pipe[2];

static void on_user_signal(int number) {
  (void)number;
  handler_hits++;
}

int prog_suspend(int initial) {
  forkable_suspend();
  if (pipe(data_pipe) != 0) {
    return -1;
  }
  struct sigaction action;
  memset(&action, 0, sizeof action);
  action.sa_handler = on_user_signal;
  sigemptyset(&action.sa_mask);
  if (sigaction(SIGUSR1, &action, 0) != 0) {
    return -2;
  }
  sigset_t blocked;
  sigemptyset(&blocked);
  sigaddset(&blocked, SIGUSR1);
  if (sigprocmask(SIG_BLOCK, &blocked, 0) != 0) {
    return -3;
  }

  int pid = fork();
  if (pid == 0) {
    close(data_pipe[0]);
    // The first process is pid 1 in this kernel.
    kill(1, SIGUSR1);
    close(data_pipe[1]);
    return 13;
  }
  close(data_pipe[1]);

  sigset_t empty;
  sigemptyset(&empty);
  errno = 0;
  int suspend_result = sigsuspend(&empty);
  int suspend_errno = errno;
  int interrupted = suspend_result == -1 && suspend_errno == EINTR ? 1 : 0;

  sigset_t current;
  sigemptyset(&current);
  int restored = 0;
  if (sigprocmask(SIG_BLOCK, 0, &current) == 0 &&
      sigismember(&current, SIGUSR1) == 1) {
    restored = 1;
  }

  close(data_pipe[0]);
  int status = 0;
  int reaped = waitpid(pid, &status, 0) > 0 ? 1 : 0;
  return interrupted * 10000 + (handler_hits == 1 ? 1000 : 0) +
         restored * 100 + reaped * 10 + ((status >> 8) & 0xff);
}

int em_x11_suspend_start(void) {
  forkable_kernel_init();
  void *root = prog_suspend_coro(0);
  return forkable_kernel_run(root);
}
