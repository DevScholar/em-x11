#include <stdio.h>

extern int em_x11_helper_start(void);

int main(void) {
  printf("helper parent %d\n", em_x11_helper_start());
  return 0;
}
