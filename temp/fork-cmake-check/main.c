#include <stdio.h>

extern int em_x11_fork_demo(void);

// The demo asks the window for a click after the fork. This check has no
// display, so the bridge reports one click and returns at once.
int em_x11_demo_wait_for_click(int is_child) {
  (void)is_child;
  return 1;
}

int main(void) {
  int codes = em_x11_fork_demo();
  printf("fork-hello parent %d child %d\n", codes / 10000, codes % 10000);
  return 0;
}
