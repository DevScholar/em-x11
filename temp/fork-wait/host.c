#include <stdio.h>

extern int em_x11_wait_wait_first(void);
extern int em_x11_wait_child_first(void);
extern int em_x11_wait_two_children(void);
extern int em_x11_wait_parallel_parents(void);
extern int em_x11_wait_nohang(void);
extern int em_x11_wait_slot_reuse(void);
extern int forkable_kernel_exit(int pid);
extern int forkable_kernel_debug_waits(void);

int main(void) {
  int first = em_x11_wait_wait_first();
  printf("wait first parent %d reaped %d blocked %d\n", first,
         forkable_kernel_exit(2), forkable_kernel_debug_waits());

  int second = em_x11_wait_child_first();
  printf("child first parent %d reaped %d blocked %d\n", second,
         forkable_kernel_exit(2), forkable_kernel_debug_waits());

  int third = em_x11_wait_two_children();
  printf("two children parent %d reaped %d %d blocked %d\n", third,
         forkable_kernel_exit(2), forkable_kernel_exit(3), forkable_kernel_debug_waits());
  int parallel = em_x11_wait_parallel_parents();
  printf("parallel parents parent %d\n", parallel);

  int nohang = em_x11_wait_nohang();
  printf("nohang then block parent %d\n", nohang);

  int reuse = em_x11_wait_slot_reuse();
  printf("slot reuse parent %d\n", reuse);
  return 0;
}
