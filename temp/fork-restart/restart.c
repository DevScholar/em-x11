// SA_RESTART reissues an interrupted read, the flag off leaves EINTR.
//
// The parent installs one handler with SA_RESTART for SIGUSR1 and one without
// it for SIGUSR2. A child sends the signal and writes one byte into its pipe.
// The first read is interrupted after the handler runs and is reissued, so it
// returns the byte. The second read is interrupted the same way and returns
// minus one with EINTR.
//
// The result packs one probe per case, both handler hits and the two reaped
// children, which is 1 * 10000 + 1 * 1000 + 1 * 100 + 1 * 10 + 1 = 11111.

#include <errno.h>
#include <signal.h>
#include <stddef.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern void forkable_suspend(void);
extern void *prog_restart_coro(int initial) __asm__("prog_restart.coro");

static int restart_hits;
static int plain_hits;
static int restart_pipe[2];
static int plain_pipe[2];

static void on_restart_signal(int number) {
  (void)number;
  restart_hits++;
}

static void on_plain_signal(int number) {
  (void)number;
  plain_hits++;
}

int prog_restart(int initial) {
  forkable_suspend();
  if (pipe(restart_pipe) != 0 || pipe(plain_pipe) != 0) {
    return -1;
  }

  struct sigaction restart_action;
  memset(&restart_action, 0, sizeof restart_action);
  restart_action.sa_handler = on_restart_signal;
  restart_action.sa_flags = SA_RESTART;
  sigemptyset(&restart_action.sa_mask);
  struct sigaction plain_action;
  memset(&plain_action, 0, sizeof plain_action);
  plain_action.sa_handler = on_plain_signal;
  plain_action.sa_flags = 0;
  sigemptyset(&plain_action.sa_mask);
  if (sigaction(SIGUSR1, &restart_action, 0) != 0 ||
      sigaction(SIGUSR2, &plain_action, 0) != 0) {
    return -2;
  }

  int restart_child = fork();
  if (restart_child == 0) {
    // One turn of delay, so the parent reaches its read before the signal.
    forkable_suspend();
    close(restart_pipe[0]);
    // The first process is pid 1 in this kernel.
    kill(1, SIGUSR1);
    write(restart_pipe[1], "x", 1);
    close(restart_pipe[1]);
    return 11;
  }
  close(restart_pipe[1]);
  char restart_byte = 0;
  errno = 0;
  int restart_result = read(restart_pipe[0], &restart_byte, 1);
  int restart_ok = restart_result == 1 && restart_byte == 'x' ? 1 : 0;
  close(restart_pipe[0]);
  int restart_status = 0;
  int restart_reaped = waitpid(restart_child, &restart_status, 0) > 0 ? 1 : 0;

  int plain_child = fork();
  if (plain_child == 0) {
    forkable_suspend();
    close(plain_pipe[0]);
    kill(1, SIGUSR2);
    write(plain_pipe[1], "y", 1);
    close(plain_pipe[1]);
    return 12;
  }
  close(plain_pipe[1]);
  char plain_byte = 0;
  errno = 0;
  int plain_result = read(plain_pipe[0], &plain_byte, 1);
  int plain_ok = plain_result == -1 && errno == EINTR ? 1 : 0;
  close(plain_pipe[0]);
  int plain_status = 0;
  int plain_reaped = waitpid(plain_child, &plain_status, 0) > 0 ? 1 : 0;

  int hits = restart_hits == 1 && plain_hits == 1 ? 1 : 0;
  return restart_ok * 10000 + plain_ok * 1000 + hits * 100 +
         restart_reaped * 10 + plain_reaped;
}

int em_x11_restart_start(void) {
  forkable_kernel_init();
  void *root = prog_restart_coro(0);
  return forkable_kernel_run(root);
}
