// Host for the coexistence demo. JSPI runs before the fork and again after it,
// so the kernel copies its images in a module that already parked through a
// suspending import.

#include <stdio.h>

extern int em_x11_fork_demo(void);
extern int jspi_count(int start);

int main(void) {
  int before = jspi_count(2);
  printf("jspi before fork %d\n", before);

  int codes = em_x11_fork_demo();
  printf("fork parent %d child %d\n", codes / 100, codes % 100);

  int after = jspi_count(20);
  printf("jspi after fork %d\n", after);
  return 0;
}
