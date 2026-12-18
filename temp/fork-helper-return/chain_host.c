#include <stdio.h>

extern int em_x11_chain_start(void);

int main(void) {
  printf("chain parent %d\n", em_x11_chain_start());
  return 0;
}
