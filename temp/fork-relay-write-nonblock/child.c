// The program that runs in the second instance.
//
// It puts the relayed descriptor into nonblocking mode and writes 200 bytes three
// times. The first call fills the parent pipe and returns 128, the count that
// landed, without staying open. The next two calls find no room and return minus
// one with EAGAIN, so a nonblocking write never keeps the request alive.
//
// The exit code packs the three outcomes as 8 + 4 + 2 = 14.

#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void forkable_suspend(void);
extern void *prog_nbw_child_coro(int initial) __asm__("prog_nbw_child.coro");

#define PAYLOAD_SIZE 200
#define PARTIAL_COUNT 128

static char payload[PAYLOAD_SIZE];

int prog_nbw_child(int initial) {
  forkable_suspend();
  for (int index = 0; index < PAYLOAD_SIZE; index++) {
    payload[index] = 'a';
  }
  if (fcntl(1, F_SETFL, O_NONBLOCK) != 0) {
    return 70;
  }
  int score = 0;
  int first = write(1, payload, PAYLOAD_SIZE);
  if (first == PARTIAL_COUNT) {
    score += 8;
  }
  errno = 0;
  int second = write(1, payload, PAYLOAD_SIZE);
  if (second == -1 && errno == EAGAIN) {
    score += 4;
  }
  errno = 0;
  int third = write(1, payload, PAYLOAD_SIZE);
  if (third == -1 && errno == EAGAIN) {
    score += 2;
  }
  return score;
}

int em_x11_child_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_nbw_child_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_child_status(void) { return forkable_kernel_run_status(); }
