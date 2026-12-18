#include <stdio.h>

extern int em_x11_signals_start(void);

int main(void) {
  printf("signals parent %d\n", em_x11_signals_start());
  return 0;
}
