// A small program from the path table. It reads its input descriptor, raises
// the letters and writes the result to its output descriptor. Both descriptors
// point at pipes in the instance that exec'd it, so the host relays the read
// and the write.

#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void *prog_upper_coro(int initial) __asm__("prog_upper.coro");

int prog_upper(int initial) {
  char buffer[8];
  int count = read(0, buffer, 8);
  if (count <= 0) {
    return 0;
  }
  for (int index = 0; index < count; index++) {
    if (buffer[index] >= 'a' && buffer[index] <= 'z') {
      buffer[index] = (char)(buffer[index] - 32);
    }
  }
  return write(1, buffer, count) == count ? 0 : 1;
}

int em_x11_program_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_upper_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_program_status(void) { return forkable_kernel_run_status(); }
