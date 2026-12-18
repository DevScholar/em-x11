// A program that waits for one byte and then leaves. Seven copies of it run at
// once on the same input pipe, and the eighth fork finds no process table entry.
// A copy blocks on the empty pipe, which is what keeps its exec slot busy while
// the next fork is made.

#include <unistd.h>

extern int microkernel_run(void *root);
extern int microkernel_run_status(void);
extern int microkernel_parse_arguments(int size);
extern void *prog_hold_coro(int initial) __asm__("prog_hold.coro");

int prog_hold(int initial) {
  char byte = 0;
  read(0, &byte, 1);
  return 0;
}

int em_x11_program_main(int argument_bytes) {
  if (microkernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_hold_coro(0);
  return microkernel_run(root);
}

int em_x11_program_status(void) { return microkernel_run_status(); }
