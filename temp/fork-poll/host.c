#include <stdio.h>

extern int em_x11_poll_start(void);

int main(void) {
  int result = em_x11_poll_start();
  printf("poll parent %d\n", result);
  return 0;
}
