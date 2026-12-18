#include <stdio.h>

extern int em_x11_offset_start(void);

int main(void) {
  printf("offset parent %d\n", em_x11_offset_start());
  return 0;
}
