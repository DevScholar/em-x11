// The program that runs in the second instance.
//
// It writes one byte, then spends five turns in a suspend loop. The host steps
// this instance one turn at a time, so a signal can arrive while the loop is
// still running. The handler must have run before the loop ends, which the exit
// code records as 40 + 4 for the empty start + 2 for the hit inside the loop =
// 46. The answer byte goes back through the relay once the loop is done.

#include <signal.h>
#include <string.h>
#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void forkable_suspend(void);
extern void *prog_poll_child_coro(int initial) __asm__("prog_poll_child.coro");

static int handler_hits;

static void on_user_signal(int number) {
  (void)number;
  handler_hits++;
}

int prog_poll_child(int initial) {
  forkable_suspend();
  struct sigaction action;
  memset(&action, 0, sizeof action);
  action.sa_handler = on_user_signal;
  sigemptyset(&action.sa_mask);
  if (sigaction(SIGUSR1, &action, 0) != 0) {
    return 90;
  }
  if (write(1, "R", 1) != 1) {
    return 91;
  }
  int before_loop = handler_hits;
  int hit_in_loop = 0;
  for (int round = 0; round < 5; round++) {
    forkable_suspend();
    if (handler_hits > 0) {
      hit_in_loop = 1;
    }
  }
  if (write(1, hit_in_loop != 0 ? "A" : "B", 1) != 1) {
    return 92;
  }
  return 40 + (before_loop == 0 ? 4 : 0) + (hit_in_loop != 0 ? 2 : 0);
}

int em_x11_child_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_poll_child_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_child_status(void) { return forkable_kernel_run_status(); }
