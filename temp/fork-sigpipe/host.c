#include <stdio.h>

extern int em_x11_sigpipe_start(void);

int main(void) {
  printf("sigpipe parent %d\n", em_x11_sigpipe_start());
  return 0;
}
