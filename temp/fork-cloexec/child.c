// The program that runs in the second instance.
//
// Only descriptor 1 survives the exec. The write is relayed by the host into
// the pipe that the parent is reading, and the exit code tells the parent that
// the message reached the other instance unchanged.

#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void forkable_suspend(void);
extern void *prog_b_coro(int initial) __asm__("prog_b.coro");

static char message[] = "cloexec out";

int prog_b(int initial) {
  forkable_suspend();
  // Descriptor 6 was a write end marked close on exec through fcntl, so it must
  // be gone here. A surviving descriptor would take the write and add ten.
  int stray = write(6, message, 1);
  int written = write(1, message, 11);
  return 7 + (written == 11 ? 0 : 100) + (stray == -1 ? 0 : 10);
}

int em_x11_child_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_b_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_child_status(void) { return forkable_kernel_run_status(); }
