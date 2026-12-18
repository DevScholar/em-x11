#include <stdio.h>

extern int em_x11_exec_demo(void);
extern void microkernel_init(void);
extern int microkernel_debug_execs(void);

int main(void) {
  microkernel_init();
  int parent = em_x11_exec_demo();
  printf("exec parent %d execs %d\n", parent, microkernel_debug_execs());
  return 0;
}
