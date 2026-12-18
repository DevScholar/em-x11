#include <stdio.h>

extern int em_x11_suspend_start(void);

int main(void) {
  printf("suspend parent %d\n", em_x11_suspend_start());
  return 0;
}
