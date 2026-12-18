// The program the nested exec starts. It writes on the descriptor its parent
// program inherited, so the byte travels through a relay of a relay to the pipe
// the script instance holds.
#include <unistd.h>

extern int microkernel_run(void *root);
extern int microkernel_run_status(void);
extern int microkernel_parse_arguments(int size);
extern void *prog_inner_coro(int initial) __asm__("prog_inner.coro");

int prog_inner(int initial) {
  return write(1, "7", 1) == 1 ? 0 : 1;
}

int em_x11_program_main(int argument_bytes) {
  if (microkernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_inner_coro(0);
  return microkernel_run(root);
}

int em_x11_program_status(void) { return microkernel_run_status(); }
