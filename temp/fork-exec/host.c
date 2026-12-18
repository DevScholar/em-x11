#include <stdio.h>

extern int em_x11_exec_demo(void);
extern void forkable_kernel_init(void);
extern int forkable_kernel_debug_execs(void);

int main(void) {
  forkable_kernel_init();
  int parent = em_x11_exec_demo();
  printf("exec parent %d execs %d\n", parent, forkable_kernel_debug_execs());
  return 0;
}
