// The program that runs in the second instance.
//
// It writes 200 bytes into the relayed descriptor. The parent pipe holds 128, so
// the first request can only be partly accepted. The kernel keeps the offset and
// hands the rest over on later turns, so the reader sees each byte once and the
// loop ends with 200. The exit code is that count.

#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void forkable_suspend(void);
extern void *prog_relay_child_coro(int initial) __asm__("prog_relay_child.coro");

#define PAYLOAD_SIZE 200

static char payload[PAYLOAD_SIZE];

int prog_relay_child(int initial) {
  forkable_suspend();
  for (int index = 0; index < PAYLOAD_SIZE; index++) {
    payload[index] = 'a' + index % 26;
  }
  int total = 0;
  while (total < PAYLOAD_SIZE) {
    int chunk = write(1, payload + total, PAYLOAD_SIZE - total);
    if (chunk <= 0) {
      break;
    }
    total += chunk;
  }
  return total;
}

int em_x11_child_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_relay_child_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_child_status(void) { return forkable_kernel_run_status(); }
