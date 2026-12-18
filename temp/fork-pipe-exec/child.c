// The program that runs in the second instance.
//
// Descriptor 1 was inherited from the child that exec'd and points at the pipe
// in the first instance. The write call is relayed by the host, so the message
// reaches the parent that is reading the other end.

#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void forkable_suspend(void);
extern void *prog_b_coro(int initial) __asm__("prog_b.coro");

static char message[] = "hello pipe\n";

int prog_b(int initial) {
  forkable_suspend();
  int written = write(1, message, 11);
  return 7 + (written == 11 ? 0 : 100);
}

int em_x11_child_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_b_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_child_status(void) { return forkable_kernel_run_status(); }
