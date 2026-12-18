// The reader of the queue line. Two programs write 200 bytes each into the pipe
// behind their relayed descriptors, so this program reads 400 before the end of
// the stream. It only exits zero when the whole block arrived, which fails if a
// parked writer is never woken or the wake loses a part of the request.

#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void *prog_sink_coro(int initial) __asm__("prog_sink.coro");

#define EXPECTED_SIZE 400

int prog_sink(int initial) {
  char buffer[64];
  int total = 0;
  int got = 0;
  int seen = 0;
  while ((got = read(0, buffer, 64)) > 0) {
    total += got;
    for (int index = 0; index < got; index++) {
      if (buffer[index] == 'B') {
        seen++;
      }
    }
  }
  if (total != EXPECTED_SIZE || seen != EXPECTED_SIZE) {
    return 1;
  }
  return 0;
}

int em_x11_program_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_sink_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_program_status(void) { return forkable_kernel_run_status(); }
