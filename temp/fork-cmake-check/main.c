#include <stdio.h>

extern int em_x11_fork_demo(void);

int main(void) {
  int codes = em_x11_fork_demo();
  printf("fork-hello parent %d child %d\n", codes / 10000, codes % 10000);
  return 0;
}
