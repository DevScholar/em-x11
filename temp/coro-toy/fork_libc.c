#include <string.h>

extern int hwjs_fork(void);
extern void hwjs_suspend(void);
extern int hwjs_kernel_run(void *root);
extern int hwjs_kernel_exit(int pid);
extern int hwjs_kernel_private_regions(void);
extern int hwjs_kernel_private_size(void);
extern void *process_main_coro(int initial) __asm__("process_main.coro");

// The last two next steps on the roadmap at once. A suspend point sits in a
// function that also calls real libc, and a plain global has to follow the
// process image so the two processes keep separate values.
static int process_counter = 0;

static int measure(const char *text) {
  int length = (int)strlen(text);
  hwjs_suspend();
  return length;
}

int process_main(int initial) {
  process_counter = measure("abcdef");
  int pid = hwjs_fork();
  if (pid == 0) {
    process_counter += 2;
    return process_counter;
  }
  process_counter += 1;
  return process_counter;
}

int hwjs_run(int initial) {
  void *root = process_main_coro(initial);
  return hwjs_kernel_run(root);
}
