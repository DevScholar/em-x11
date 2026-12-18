#include <stdio.h>

extern int em_x11_pipe_start(void);

int main(void) {
  int result = em_x11_pipe_start();
  printf("pipe parent %d\n", result);
  return 0;
}
