#include <stdio.h>

extern int em_x11_restart_start(void);

int main(void) {
  printf("restart parent %d\n", em_x11_restart_start());
  return 0;
}
