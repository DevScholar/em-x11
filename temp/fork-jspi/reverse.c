// The direction that cannot work. A JSPI function has no frame to save, so a
// suspendable callee cannot park under it.

#include <emscripten.h>

extern void forkable_suspend(void);

int suspendable_leaf(int value) {
  forkable_suspend();
  return value;
}

int jspi_caller(int value) {
  emscripten_sleep(1);
  return suspendable_leaf(value) + 1;
}
