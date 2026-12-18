// The program that runs in the second instance.
//
// The first write tells the parent, through the host, that the handler is
// installed. The read on descriptor 0 is a relay back to the pipe in the first
// instance and never gets data, because the parent sends a signal instead. The
// handler runs, the read reports minus one with EINTR, and the second write
// carries the answer back. The two byte counts and the handler are packed into
// the exit code, which is 40 + 2 + 1 = 43.

#include <errno.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void forkable_suspend(void);
extern void *prog_signal_child_coro(int initial)
    __asm__("prog_signal_child.coro");

static int handler_hits;

static void on_user_signal(int number) {
  (void)number;
  handler_hits++;
}

int prog_signal_child(int initial) {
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
  char byte = 0;
  int read_count = read(0, &byte, 1);
  int interrupted = read_count == -1 && errno == EINTR ? 2 : 0;
  if (write(1, interrupted != 0 ? "A" : "B", 1) != 1) {
    return 92;
  }
  return 40 + interrupted + handler_hits;
}

int em_x11_child_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_signal_child_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_child_status(void) { return forkable_kernel_run_status(); }
