// A program that fills the pipe behind its relayed descriptor in one call. The
// first 128 bytes fit, the rest has to wait for the reader, so the call parks
// and the host wakes it after the instance that owns the pipe has drained it.
// The block is one byte so the reader can tell the whole payload arrived.

#include <unistd.h>

extern int microkernel_run(void *root);
extern int microkernel_run_status(void);
extern int microkernel_parse_arguments(int size);
extern void *prog_big_coro(int initial) __asm__("prog_big.coro");

#define PAYLOAD_SIZE 200

static char payload[PAYLOAD_SIZE];

int prog_big(int initial) {
  for (int index = 0; index < PAYLOAD_SIZE; index++) {
    payload[index] = 'B';
  }
  if (write(1, payload, PAYLOAD_SIZE) != PAYLOAD_SIZE) {
    return 1;
  }
  return 0;
}

int em_x11_program_main(int argument_bytes) {
  if (microkernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_big_coro(0);
  return microkernel_run(root);
}

int em_x11_program_status(void) { return microkernel_run_status(); }
