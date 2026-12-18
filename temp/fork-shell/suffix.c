// A small program from the path table. It reads its input descriptor, appends
// one character and writes the result to its output descriptor, so the third
// stage output is longer than what the first stage wrote. The host relays both
// descriptors into the instance that exec'd it.

#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void *prog_suffix_coro(int initial) __asm__("prog_suffix.coro");

int prog_suffix(int initial) {
  char buffer[8];
  int count = read(0, buffer, 7);
  if (count <= 0) {
    return 0;
  }
  buffer[count] = '!';
  return write(1, buffer, count + 1) == count + 1 ? 0 : 1;
}

int em_x11_program_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_suffix_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_program_status(void) { return forkable_kernel_run_status(); }
