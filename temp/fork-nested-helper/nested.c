// Nested suspendable callees.
//
// The root calls middle, and middle calls leaf before its own first suspend, so
// two child frames appear during one resume. The leaf only suspends, no fork, so
// nothing else keeps the root from resuming middle before the leaf has run.
//
// The leaf returns 21 and writes 1 through the pointer, middle passes the value
// up, and the root returns 21 * 100 + 1 = 2101.

#include <stddef.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern void forkable_suspend(void);
extern void *prog_nested_coro(int initial) __asm__("prog_nested.coro");

static int leaf(int base, int *slot) {
  forkable_suspend();
  int value = base + 1;
  *slot = 1;
  return value;
}

static int middle(int base, int *slot) {
  int inner = 0;
  int value = leaf(base + 10, &inner);
  *slot = inner;
  return value;
}

int prog_nested(int initial) {
  forkable_suspend();
  int slot = 0;
  int value = middle(10, &slot);
  return value * 100 + slot;
}

int em_x11_nested_start(void) {
  forkable_kernel_init();
  return forkable_kernel_run(prog_nested_coro(0));
}
