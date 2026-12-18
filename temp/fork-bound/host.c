#include <stdio.h>

extern int em_x11_fork_bound_start(void);
extern int em_x11_fork_bound_static_end(void);
extern int em_x11_fork_bound_child_bytes(void);
extern int em_x11_fork_bound_child_brk(void);
extern int em_x11_fork_bound_parent_bytes(void);
extern int em_x11_fork_bound_parent_brk(void);
extern int em_x11_fork_bound_second_fork(void);
extern int em_x11_fork_bound_second_errno(void);
extern int em_x11_fork_bound_limit(void);
extern int em_x11_fork_bound_arena(void);

int main(void) {
  int root = em_x11_fork_bound_start();
  printf("bound root exit %d\n", root);
  printf("bound static end %d\n", em_x11_fork_bound_static_end());
  printf("bound child bytes %d brk %d\n", em_x11_fork_bound_child_bytes(),
         em_x11_fork_bound_child_brk());
  printf("bound parent bytes %d brk %d\n", em_x11_fork_bound_parent_bytes(),
         em_x11_fork_bound_parent_brk());
  printf("bound second fork %d errno %d\n", em_x11_fork_bound_second_fork(),
         em_x11_fork_bound_second_errno());
  printf("bound arena peak %d limit %d\n", em_x11_fork_bound_arena(),
         em_x11_fork_bound_limit());
  return 0;
}
