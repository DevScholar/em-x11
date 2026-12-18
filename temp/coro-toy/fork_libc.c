#include <string.h>

extern int forkable_fork(void);
extern void forkable_suspend(void);
extern int forkable_kernel_run(void *root);
extern int forkable_kernel_exit(int pid);
extern int forkable_kernel_private_regions(void);
extern int forkable_kernel_private_size(void);
extern void *process_main_coro(int initial) __asm__("process_main.coro");

// The last two next steps on the roadmap at once. A suspend point sits in a
// function that also calls real libc, and a plain global has to follow the
// process image so the two processes keep separate values.
static int process_counter = 0;

static int measure(const char *text) {
  int length = (int)strlen(text);
  forkable_suspend();
  return length;
}

int process_main(int initial) {
  process_counter = measure("abcdef");
  int pid = forkable_fork();
  if (pid == 0) {
    process_counter += 2;
    return process_counter;
  }
  process_counter += 1;
  return process_counter;
}

int forkable_run(int initial) {
  void *root = process_main_coro(initial);
  return forkable_kernel_run(root);
}
