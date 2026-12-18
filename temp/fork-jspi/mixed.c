// Negative case. One function that reaches for both mechanisms has to stop the
// pass, because a JSPI park unwinds the stack that a copied frame needs.

#include <emscripten.h>

extern void forkable_suspend(void);

int mixed_mechanisms(int value) {
  forkable_suspend();
  emscripten_sleep(1);
  return value + 1;
}
