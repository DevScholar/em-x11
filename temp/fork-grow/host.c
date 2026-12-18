#include <stdio.h>

extern int em_x11_fork_grow_run(void);
extern int em_x11_fork_grow_base_offset(void);
extern int em_x11_fork_grow_parent_offset(void);
extern int em_x11_fork_grow_parent_leak_unit(void);
extern int em_x11_fork_grow_child_offset(void);
extern int em_x11_fork_grow_child_status(void);
extern int em_x11_fork_grow_limit(void);
extern int em_x11_fork_grow_overflow(void);

int main(void) {
  int code = em_x11_fork_grow_run();
  printf("grow root exit %d\n", code);
  printf("grow offsets base %d parent %d child %d\n",
         em_x11_fork_grow_base_offset(), em_x11_fork_grow_parent_offset(),
         em_x11_fork_grow_child_offset());
  printf("grow parent leak %d child wait %d\n",
         em_x11_fork_grow_parent_leak_unit(), em_x11_fork_grow_child_status());
  printf("grow limit %d overflow %d\n", em_x11_fork_grow_limit(),
         em_x11_fork_grow_overflow());
  return 0;
}
