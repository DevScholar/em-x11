// A program from the path table that reads more than one pipe can hold. The
// builder on the other end writes 200 bytes, so the read asks for 256 and only
// returns when the producer has filled the rest or closed. The write back is
// 200 bytes, larger than the result pipe, so the host takes it in parts.

#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void *prog_drain_coro(int initial) __asm__("prog_drain.coro");

int prog_drain(int initial) {
  char buffer[256];
  int total = 0;
  while (total < 256) {
    int count = read(0, buffer + total, 256 - total);
    if (count <= 0) {
      break;
    }
    total += count;
  }
  for (int index = 0; index < total; index++) {
    if (buffer[index] >= 'a' && buffer[index] <= 'z') {
      buffer[index] = (char)(buffer[index] - 32);
    }
  }
  int written = 0;
  while (written < total) {
    int count = write(1, buffer + written, total - written);
    if (count <= 0) {
      return 1;
    }
    written += count;
  }
  return total == 200 ? 0 : 1;
}

int em_x11_program_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_drain_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_program_status(void) { return forkable_kernel_run_status(); }
