// A small program from the path table. It writes the word the first stage of
// the shell script starts with, then leaves. Its output descriptor points at a
// pipe in the instance that exec'd it, so the write is relayed through the
// host.

#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void *prog_shout_coro(int initial) __asm__("prog_shout.coro");

int prog_shout(int initial) {
  char word[2] = {'h', 'i'};
  return write(1, word, 2) == 2 ? 0 : 1;
}

int em_x11_program_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_shout_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_program_status(void) { return forkable_kernel_run_status(); }
