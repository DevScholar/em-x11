#include <stdio.h>

extern int em_x11_fork_heap_run(void);
extern int em_x11_fork_heap_offset(void);
extern int em_x11_fork_heap_wide_offset(void);
extern int em_x11_fork_heap_over_offset(void);
extern int em_x11_fork_heap_small_result(void);
extern int em_x11_fork_heap_wide_result(void);
extern int em_x11_fork_heap_over_fork(void);
extern int em_x11_fork_heap_over_errno(void);
extern int em_x11_fork_heap_arena_peak(void);
extern int em_x11_fork_heap_arena_limit(void);
extern int em_x11_fork_heap_arena_refused(void);

int main(void) {
  int code = em_x11_fork_heap_run();
  printf("fork heap %d\n", code);
  printf("heap block offset %d %d %d\n", em_x11_fork_heap_offset(),
         em_x11_fork_heap_wide_offset(), em_x11_fork_heap_over_offset());
  printf("heap result small %d\n", em_x11_fork_heap_small_result());
  printf("heap result wide %d\n", em_x11_fork_heap_wide_result());
  printf("heap third fork %d errno %d\n", em_x11_fork_heap_over_fork(),
         em_x11_fork_heap_over_errno());
  printf("heap arena peak %d limit %d refused %d\n",
         em_x11_fork_heap_arena_peak(), em_x11_fork_heap_arena_limit(),
         em_x11_fork_heap_arena_refused());
  return 0;
}
