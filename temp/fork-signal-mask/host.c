#include <stdio.h>

extern int em_x11_mask_start(void);

int main(void) {
  printf("mask parent %d\n", em_x11_mask_start());
  return 0;
}
