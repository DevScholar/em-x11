// A chain of four suspendable frames, each waiting on the next one.
//
// Every level calls the next after its own first suspend, so when the deepest
// frame appears its parent is parked inside the frame above it. Each level adds
// one to the value below it and writes that value through the caller pointer, so
// a frame that runs before its child, or one whose result is taken too early,
// cannot produce the packed number.
//
// The deepest frame gets 12 and returns 13, the middle frames return 14 and 15,
// and the root returns 15 * 100 + 1 = 1501, where the low part is the value the
// deepest frame wrote through the pointer.

#include <stddef.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern void forkable_suspend(void);
extern void *prog_chain_coro(int initial) __asm__("prog_chain.coro");

static int leaf(int base, int *slot) {
  forkable_suspend();
  *slot = 1;
  return base + 1;
}

static int middle(int base, int *slot) {
  forkable_suspend();
  int inner = 0;
  int value = leaf(base + 1, &inner);
  *slot = inner;
  return value + 1;
}

static int upper(int base, int *slot) {
  forkable_suspend();
  int inner = 0;
  int value = middle(base + 1, &inner);
  *slot = inner;
  return value + 1;
}

int prog_chain(int initial) {
  forkable_suspend();
  int slot = 0;
  int value = upper(10, &slot);
  return value * 100 + slot;
}

int em_x11_chain_start(void) {
  forkable_kernel_init();
  return forkable_kernel_run(prog_chain_coro(0));
}
