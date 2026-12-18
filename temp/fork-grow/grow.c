// Where a forked child's next allocation lands.
//
// The kernel copies the libc static span and the arena for every process, so a
// child should continue from the break it had at the fork, and a block of the
// same size should sit at the same offset in both processes. The break itself
// is not part of either copy, so this probe measures what the child does with
// it. A base block is allocated before the fork, then both processes allocate
// 512 KiB. The child reports the offset of its block in its exit code, in 8 KiB
// units, and the parent reads it through waitpid and scans its own block for the
// child byte.

#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

extern int forkable_fork(void);
extern void forkable_suspend(void);
extern int forkable_waitpid(int pid, int *status, int options);
extern int forkable_kernel_run(void *root);
extern int forkable_kernel_arena_limit(void);
extern int forkable_kernel_libc_overflow(void);
extern void *grow_probe_coro(int initial) __asm__("grow_probe.coro");

#define GROW_BASE_SIZE (768 * 1024)
#define GROW_BLOCK_SIZE (512 * 1024)
#define GROW_BASE_PATTERN 0x11
#define GROW_PARENT_PATTERN 0x22
#define GROW_CHILD_PATTERN 0x33
// One byte leaves the child, and the offsets reach beyond 1 MiB.
#define GROW_UNIT 8192
#define GROW_ALL_GOOD 255
#define GROW_NO_MEMORY 254

extern unsigned char __heap_base;

static unsigned int grow_base_offset;
static unsigned int grow_parent_offset;
static int grow_parent_leak_unit;
static int grow_child_unit;
static int grow_child_status;

static void fill_block(unsigned char *block, int size, unsigned char value) {
  for (int index = 0; index < size; index++) {
    block[index] = value;
  }
}

static int scan_block(const unsigned char *block, int size,
                      unsigned char value) {
  for (int index = 0; index < size; index++) {
    if (block[index] != value) {
      return index / 4096;
    }
  }
  return GROW_ALL_GOOD;
}

int grow_probe(int initial) {
  unsigned char *base = malloc(GROW_BASE_SIZE);
  if (base == 0) {
    return GROW_NO_MEMORY;
  }
  fill_block(base, GROW_BASE_SIZE, GROW_BASE_PATTERN);
  grow_base_offset = (unsigned int)(base - &__heap_base);

  int child = forkable_fork();
  if (child == 0) {
    // The child parks at the top so the parent writes its block first.
    forkable_suspend();
    unsigned char *block = malloc(GROW_BLOCK_SIZE);
    if (block == 0) {
      return GROW_NO_MEMORY;
    }
    fill_block(block, GROW_BLOCK_SIZE, GROW_CHILD_PATTERN);
    forkable_suspend();
    return (int)((block - &__heap_base) / GROW_UNIT);
  }
  if (child < 0) {
    return GROW_NO_MEMORY;
  }
  unsigned char *block = malloc(GROW_BLOCK_SIZE);
  if (block == 0) {
    return GROW_NO_MEMORY;
  }
  grow_parent_offset = (unsigned int)(block - &__heap_base);
  fill_block(block, GROW_BLOCK_SIZE, GROW_PARENT_PATTERN);
  forkable_suspend();
  // The child ran while this process was parked.
  grow_parent_leak_unit = scan_block(block, GROW_BLOCK_SIZE,
                                     GROW_PARENT_PATTERN);
  int status = 0;
  forkable_waitpid(child, &status, 0);
  grow_child_status = status;
  grow_child_unit = (status >> 8) & 0xff;
  return grow_parent_leak_unit == GROW_ALL_GOOD ? 0 : GROW_NO_MEMORY;
}

int em_x11_fork_grow_run(void) {
  void *root = grow_probe_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_fork_grow_base_offset(void) { return (int)grow_base_offset; }
int em_x11_fork_grow_parent_offset(void) { return (int)grow_parent_offset; }
int em_x11_fork_grow_parent_leak_unit(void) { return grow_parent_leak_unit; }
int em_x11_fork_grow_child_offset(void) { return grow_child_unit * GROW_UNIT; }
int em_x11_fork_grow_child_status(void) { return grow_child_status; }
int em_x11_fork_grow_limit(void) { return forkable_kernel_arena_limit(); }
int em_x11_fork_grow_overflow(void) { return forkable_kernel_libc_overflow(); }
