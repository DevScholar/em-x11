// The program that runs in the second instance.
//
// Descriptor 0 was inherited from the child that exec'd and points back at the
// pipe in the first instance. Both reads are relayed by the host, which carries
// the bytes from the pipe into this image.

#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void forkable_suspend(void);
extern void *prog_reader_child_coro(int initial) __asm__("prog_reader_child.coro");

static char text[8];

int prog_reader_child(int initial) {
  forkable_suspend();
  int got = read(0, text, sizeof text);
  char tail = 0;
  int closed = read(0, &tail, 1);
  return got * 10 + (closed == 0 ? 1 : 0);
}

int em_x11_child_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_reader_child_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_child_status(void) { return forkable_kernel_run_status(); }
