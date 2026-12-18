// The program that runs in the second instance.
//
// It installs a SIGUSR1 handler, forks a reader that asks a relayed descriptor
// for three bytes, and then loops for four turns. The reader parks on the empty
// pipe. The host poll hook answers one turn with a wake for that reader and a
// signal for this process together, so a single answer does both things.
//
// The parent returns 1 * 100 + 60 = 160 when the handler ran once and the reader
// got its three bytes.

#include <signal.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void forkable_suspend(void);
extern void *prog_comb_child_coro(int initial) __asm__("prog_comb_child.coro");

#define MESSAGE_SIZE 3
#define LOOP_ROUNDS 4

static int handler_hits;
static char buffer[MESSAGE_SIZE];

static void on_user_signal(int number) {
  (void)number;
  handler_hits++;
}

int prog_comb_child(int initial) {
  forkable_suspend();
  struct sigaction action;
  memset(&action, 0, sizeof action);
  action.sa_handler = on_user_signal;
  sigemptyset(&action.sa_mask);
  if (sigaction(SIGUSR1, &action, 0) != 0) {
    return 90;
  }
  int pid = fork();
  if (pid == 0) {
    int count = read(0, buffer, MESSAGE_SIZE);
    return count == MESSAGE_SIZE ? 60 : 50 + (count > 0 ? count : 0);
  }
  for (int round = 0; round < LOOP_ROUNDS; round++) {
    forkable_suspend();
  }
  int status = 0;
  int reaped = waitpid(pid, &status, 0) > 0 ? 1 : 0;
  int child_code = reaped ? (status >> 8) & 0xff : 0;
  return handler_hits * 100 + child_code;
}

int em_x11_child_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_comb_child_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_child_status(void) { return forkable_kernel_run_status(); }
