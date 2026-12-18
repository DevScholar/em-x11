#include <stdio.h>

extern int em_x11_sigwait_start(void);

int main(void) {
  printf("sigwait result %d\n", em_x11_sigwait_start());
  return 0;
}
