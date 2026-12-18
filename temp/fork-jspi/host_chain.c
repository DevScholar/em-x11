#include <stdio.h>

extern int em_x11_chain_fork_then_jspi(void);
extern int em_x11_chain_jspi_then_fork(void);

int main(void) {
  int first = em_x11_chain_fork_then_jspi();
  printf("fork then jspi parent %d child %d\n", first / 100, first % 100);

  int second = em_x11_chain_jspi_then_fork();
  printf("jspi then fork parent %d child %d\n", second / 100, second % 100);
  return 0;
}
