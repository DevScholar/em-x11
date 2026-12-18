// A heap block crossed by fork, at three sizes.
//
// The kernel copies the libc static span and the arena from __heap_base to the
// break when a process is forked. Every block in this program is filled before
// the fork and overwritten in the parent afterwards, so the child scans the
// parent's bytes wherever the copy did not reach. The exit code of a child is
// the first changed byte divided by HEAP_UNIT, or HEAP_ALL_GOOD when the whole
// block survived.
//
// The small stage fits in the old 16 KiB arena, the wide stage fits in the
// current stride, and the over stage pushes the break past the stride, where the
// fork has to be refused instead of handing the child a truncated heap.

#include <errno.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

extern int forkable_fork(void);
extern void forkable_suspend(void);
extern int forkable_waitpid(int pid, int *status, int options);
extern int forkable_kernel_run(void *root);
extern int forkable_kernel_arena_limit(void);
extern int forkable_kernel_arena_refused(void);
extern int forkable_kernel_arena_bytes(void);
extern void *heap_probe_coro(int initial) __asm__("heap_probe.coro");

#define HEAP_SMALL_SIZE (32 * 1024)
#define HEAP_WIDE_SIZE (768 * 1024)
#define HEAP_OVER_SIZE (512 * 1024)
#define HEAP_UNIT 4096
#define HEAP_PATTERN 0x5a
#define HEAP_OVERWRITE 0xa5
#define HEAP_WIDE_PATTERN 0x11
#define HEAP_WIDE_OVERWRITE 0x22
#define HEAP_OVER_PATTERN 0x77
#define HEAP_ALL_GOOD 255
#define HEAP_NO_MEMORY 254
#define HEAP_NO_CHILD 253

extern unsigned char __heap_base;

static unsigned int heap_small_offset;
static unsigned int heap_wide_offset;
static unsigned int heap_over_offset;
static int heap_small_result;
static int heap_wide_result;
static int heap_over_fork;
static int heap_over_errno;

static void fill_block(unsigned char *block, int size, unsigned char value) {
  for (int index = 0; index < size; index++) {
    block[index] = value;
  }
}

static int scan_child_block(const unsigned char *block, int size,
                            unsigned char value) {
  for (int index = 0; index < size; index++) {
    if (block[index] != value) {
      return index / HEAP_UNIT;
    }
  }
  return HEAP_ALL_GOOD;
}

// The three stages stay in this function and every child returns from the top
// of the program. A helper would return to the copied caller frame instead, and
// the child would run the stages that follow it.
int heap_probe(int initial) {
  unsigned char *small = malloc(HEAP_SMALL_SIZE);
  if (small == 0) {
    return HEAP_NO_MEMORY;
  }
  fill_block(small, HEAP_SMALL_SIZE, HEAP_PATTERN);
  heap_small_offset = (unsigned int)(small - &__heap_base);
  int child = forkable_fork();
  if (child == 0) {
    // The child parks once, so the parent overwrites the block first and the
    // scan runs against the child image.
    forkable_suspend();
    return scan_child_block(small, HEAP_SMALL_SIZE, HEAP_PATTERN);
  }
  if (child < 0) {
    return HEAP_NO_CHILD;
  }
  fill_block(small, HEAP_SMALL_SIZE, HEAP_OVERWRITE);
  forkable_suspend();
  int status = 0;
  forkable_waitpid(child, &status, 0);
  heap_small_result = (status >> 8) & 0xff;

  unsigned char *wide = malloc(HEAP_WIDE_SIZE);
  if (wide == 0) {
    return HEAP_NO_MEMORY;
  }
  fill_block(wide, HEAP_WIDE_SIZE, HEAP_WIDE_PATTERN);
  heap_wide_offset = (unsigned int)(wide - &__heap_base);
  child = forkable_fork();
  if (child == 0) {
    forkable_suspend();
    return scan_child_block(wide, HEAP_WIDE_SIZE, HEAP_WIDE_PATTERN);
  }
  if (child < 0) {
    return HEAP_NO_CHILD;
  }
  fill_block(wide, HEAP_WIDE_SIZE, HEAP_WIDE_OVERWRITE);
  forkable_suspend();
  status = 0;
  forkable_waitpid(child, &status, 0);
  heap_wide_result = (status >> 8) & 0xff;

  // The break is past the stride now, so the copy cannot hold this block and
  // the fork has to report the failure instead of starting a child.
  unsigned char *over = malloc(HEAP_OVER_SIZE);
  if (over == 0) {
    return HEAP_NO_MEMORY;
  }
  fill_block(over, HEAP_OVER_SIZE, HEAP_OVER_PATTERN);
  heap_over_offset = (unsigned int)(over - &__heap_base);
  heap_over_errno = 0;
  int third = forkable_fork();
  heap_over_fork = third;
  if (third == 0) {
    // No child is expected here. If one exists the cap moved without this
    // probe following it, and the parent continues with a wrong image.
    forkable_suspend();
    return HEAP_NO_CHILD;
  }
  if (third < 0) {
    heap_over_errno = errno;
  }
  if (third > 0) {
    status = 0;
    forkable_waitpid(third, &status, 0);
  }
  return heap_small_result + initial;
}

int em_x11_fork_heap_run(void) {
  void *root = heap_probe_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_fork_heap_offset(void) { return (int)heap_small_offset; }
int em_x11_fork_heap_wide_offset(void) { return (int)heap_wide_offset; }
int em_x11_fork_heap_over_offset(void) { return (int)heap_over_offset; }
int em_x11_fork_heap_small_result(void) { return heap_small_result; }
int em_x11_fork_heap_wide_result(void) { return heap_wide_result; }
int em_x11_fork_heap_over_fork(void) { return heap_over_fork; }
int em_x11_fork_heap_over_errno(void) { return heap_over_errno; }
int em_x11_fork_heap_arena_peak(void) { return forkable_kernel_arena_bytes(); }
int em_x11_fork_heap_arena_limit(void) { return forkable_kernel_arena_limit(); }
int em_x11_fork_heap_arena_refused(void) { return forkable_kernel_arena_refused(); }
