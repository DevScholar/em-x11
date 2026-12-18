#include <errno.h>
#include <stdlib.h>

extern int microkernel_fork(void);
extern void forkable_suspend(void);
extern int microkernel_run(void *root);
extern int microkernel_exit(int pid);
extern void *process_main_coro(int initial) __asm__("process_main.coro");

// libc keeps its state and its malloc arena outside the process image. The
// kernel copies the static data span and the arena at every switch, so the
// allocator cursor, errno, the rand seed and the bytes of a block that existed
// before the fork all belong to one process.
static int heap_anchor = 1;
static char *before_block;

int process_main(int initial) {
  forkable_suspend();
  before_block = (char *)malloc(16);
  before_block[0] = 1;
  srand(7);
  errno = 3;

  int pid = microkernel_fork();
  if (pid == 0) {
    before_block[0] = 2;
    errno = 2;
  }

  int drawn = rand() % 8;
  char *after = (char *)malloc(16);
  int offset = (int)(after - before_block) / 16;
  (void)heap_anchor;
  return errno * 1000 + drawn * 100 + offset * 10 + before_block[0];
}

int microkernel_state_run(int initial) {
  void *root = process_main_coro(initial);
  return microkernel_run(root);
}
