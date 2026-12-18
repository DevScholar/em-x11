#include <stdio.h>

extern int em_x11_exec_demo(void);
extern int microkernel_debug_execs(void);

// The same demo without microkernel_init. The kernel has no pristine copy, so it
// has to reject the exec instead of starting the new program on the old image.
int main(void) {
  int parent = em_x11_exec_demo();
  printf("exec parent %d execs %d\n", parent, microkernel_debug_execs());
  return 0;
}
