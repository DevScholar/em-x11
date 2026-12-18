// The program that runs in the second instance.
//
// It reads five bytes from a relayed descriptor that has nothing in it yet. The
// host reports that it has no bytes, and the blocking read parks the process
// until the host reports bytes. The exit code is 55 when the five bytes are the
// expected word, so a read that returned early or read the wrong bytes fails.

#include <string.h>
#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void forkable_suspend(void);
extern void *prog_read_child_coro(int initial) __asm__("prog_read_child.coro");

#define MESSAGE_SIZE 5

static char expected[MESSAGE_SIZE] = "hello";
static char buffer[MESSAGE_SIZE + 1];

int prog_read_child(int initial) {
  forkable_suspend();
  int count = read(0, buffer, MESSAGE_SIZE);
  buffer[MESSAGE_SIZE] = 0;
  if (count != MESSAGE_SIZE) {
    return 50 + count;
  }
  if (memcmp(buffer, expected, MESSAGE_SIZE) != 0) {
    return 60;
  }
  return 55;
}

int em_x11_child_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_read_child_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_child_status(void) { return forkable_kernel_run_status(); }
