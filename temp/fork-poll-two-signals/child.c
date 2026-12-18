// The program that runs in the second instance.
//
// The main process waits for a child that reads fd 0 from a pipe with index four.
// Both install a handler, so one answer from the host has to reach two processes
// and wake a pipe the old four bit field could not name.

#include <errno.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void forkable_suspend(void);
extern void *prog_two_s_child_coro(int initial) __asm__("prog_two_s_child.coro");

static volatile int reader_handlers;
static volatile int parent_handlers;

static void count_reader(int number) { reader_handlers++; }

static void count_parent(int number) { parent_handlers++; }

static int run_reader(void) {
  struct sigaction action;
  action.sa_handler = count_reader;
  action.sa_flags = 0;
  sigemptyset(&action.sa_mask);
  sigaction(SIGUSR2, &action, 0);
  char byte = 0;
  int count = -1;
  while (count < 0) {
    count = read(0, &byte, 1);
    if (count < 0 && errno != EINTR) {
      return 62;
    }
  }
  if (count != 1 || byte != 'q') {
    return 63;
  }
  return reader_handlers == 1 ? 60 : 64;
}

int prog_two_s_child(int initial) {
  forkable_suspend();
  struct sigaction action;
  action.sa_handler = count_parent;
  action.sa_flags = 0;
  sigemptyset(&action.sa_mask);
  sigaction(SIGUSR1, &action, 0);
  int reader = fork();
  if (reader == 0) {
    return run_reader();
  }
  int status = 0;
  int reaped = 0;
  while (reaped == 0) {
    if (waitpid(reader, &status, 0) > 0) {
      reaped = 1;
    }
  }
  int reader_code = (status >> 8) & 0xff;
  return (parent_handlers == 1 ? 10 : 0) + (reader_code == 60 ? 1 : 0);
}

int em_x11_child_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_two_s_child_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_child_status(void) { return forkable_kernel_run_status(); }
