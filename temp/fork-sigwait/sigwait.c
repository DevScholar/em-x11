// sigwait and sigwaitinfo on a blocked set, with no handler for the child exit.
//
// The parent blocks SIGUSR1 and SIGCHLD, installs a SIGUSR1 handler and forks a
// child that sends SIGUSR1 to pid 1 and leaves with code 60. The parent takes
// SIGUSR1 with sigwait, so the call reports zero, stores 10 and clears the bit
// without running the handler. The child exit then leaves SIGCHLD pending even
// though no handler is installed, and sigwaitinfo returns 17 with the child pid,
// CLD_EXITED and the code the child chose. The bits are 1 for the first take, 2
// for the siginfo fields and 4 for the wait, so a run that gets everything back
// returns 7. This round adds a real time number. The parent blocks SIGRTMIN and
// sends it three times, and the three takes have to return it three times,
// because a real time signal queues one instance per send while a standard
// signal collapses into one.

#include <errno.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern void forkable_suspend(void);
extern void *prog_sigwait_coro(int initial) __asm__("prog_sigwait.coro");

static int handler_hits;
static int child_pid;

static void on_user_signal(int number) {
  (void)number;
  handler_hits++;
}

int prog_sigwait(int initial) {
  if (initial < 0) {
    return 1;
  }
  forkable_suspend();
  sigset_t blocked;
  sigemptyset(&blocked);
  sigaddset(&blocked, SIGUSR1);
  sigaddset(&blocked, SIGCHLD);
  if (sigprocmask(SIG_BLOCK, &blocked, 0) != 0) {
    return 2;
  }

  struct sigaction action;
  memset(&action, 0, sizeof action);
  action.sa_handler = on_user_signal;
  sigemptyset(&action.sa_mask);
  if (sigaction(SIGUSR1, &action, 0) != 0) {
    return 3;
  }

  child_pid = fork();
  if (child_pid == 0) {
    // The first process is pid 1 in this kernel.
    kill(1, SIGUSR1);
    return 60;
  }
  if (child_pid < 0) {
    return 4;
  }

  sigset_t user_set;
  sigemptyset(&user_set);
  sigaddset(&user_set, SIGUSR1);
  int number = 0;
  int first_result = sigwait(&user_set, &number);

  sigset_t pending;
  sigemptyset(&pending);
  int pending_result = sigpending(&pending);
  int pending_after = sigismember(&pending, SIGUSR1);

  printf("sigwait parent %d child %d number %d pending %d hits %d\n",
         first_result, child_pid, number, pending_result, handler_hits);

  sigset_t child_set;
  sigemptyset(&child_set);
  sigaddset(&child_set, SIGCHLD);
  siginfo_t detail;
  memset(&detail, 0, sizeof detail);
  int info_result = sigwaitinfo(&child_set, &detail);
  printf("sigwait info %d signo %d source %d code %d status %d\n", info_result,
         detail.si_signo, (int)detail.si_pid, detail.si_code, detail.si_status);

  int status = 0;
  int reaped_pid = waitpid(child_pid, &status, 0);
  int reaped_code = (status >> 8) & 0xff;
  printf("sigwait reaped %d code %d\n", reaped_pid, reaped_code);

  int bits = 0;
  if (first_result == 0 && number == SIGUSR1 && pending_after == 0 &&
      handler_hits == 0) {
    bits += 1;
  }
  if (info_result == SIGCHLD && detail.si_signo == SIGCHLD &&
      (int)detail.si_pid == child_pid && detail.si_code == CLD_EXITED &&
      detail.si_status == 60) {
    bits += 2;
  }
  if (reaped_pid == child_pid && reaped_code == 60) {
    bits += 4;
  }

  // Every send of a real time number is an instance of its own. Three sends
  // stay three takes, and the pending bit is gone only after the third. A send
  // through kill, a take through sigwait and the same number from the set the
  // kernel keeps are all covered here.
  sigset_t real_set;
  sigemptyset(&real_set);
  int real_number = SIGRTMIN;
  sigaddset(&real_set, real_number);
  int real_blocked = sigprocmask(SIG_BLOCK, &real_set, 0) == 0;
  int real_sent = 0;
  for (int index = 0; index < 3; index++) {
    if (kill(1, real_number) == 0) {
      real_sent++;
    }
  }

  sigset_t real_pending;
  sigemptyset(&real_pending);
  sigpending(&real_pending);
  int real_member = sigismember(&real_pending, real_number) == 1;

  int real_first = 0;
  int real_second = 0;
  int real_third = 0;
  int real_first_result = sigwait(&real_set, &real_first);
  int real_second_result = sigwait(&real_set, &real_second);
  int real_third_result = sigwait(&real_set, &real_third);

  sigemptyset(&real_pending);
  sigpending(&real_pending);
  int real_after = sigismember(&real_pending, real_number) == 1;

  struct timespec no_wait;
  no_wait.tv_sec = 0;
  no_wait.tv_nsec = 0;
  errno = 0;
  int real_empty = sigtimedwait(&real_set, 0, &no_wait);
  int real_errno = errno;

  printf("sigwait realtime %d blocked %d sent %d member %d takes %d %d %d "
         "after %d empty %d errno %d\n",
         real_number, real_blocked, real_sent, real_member, real_first,
         real_second, real_third, real_after, real_empty, real_errno);

  if (real_blocked && real_sent == 3 && real_member && real_first_result == 0 &&
      real_second_result == 0 && real_third_result == 0 &&
      real_first == real_number && real_second == real_number &&
      real_third == real_number && !real_after && real_empty == -1 &&
      real_errno == EAGAIN) {
    bits += 8;
  }
  return bits;
}

int em_x11_sigwait_start(void) {
  forkable_kernel_init();
  void *root = prog_sigwait_coro(0);
  return forkable_kernel_run(root);
}
