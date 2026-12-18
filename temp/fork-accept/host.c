#include <stdio.h>

extern int em_x11_fork_accept_start(void);
extern int em_x11_fork_accept_payload_size(void);
extern int em_x11_fork_accept_read_bytes(void);
extern int em_x11_fork_accept_child_pid(void);
extern int em_x11_fork_accept_reaped_pid(void);
extern int em_x11_fork_accept_child_code(void);
extern int em_x11_fork_accept_child_exited(void);
extern const char *em_x11_fork_accept_text(void);

int main(void) {
  int root = em_x11_fork_accept_start();
  printf("accept root exit %d\n", root);
  printf("accept child pid %d reaped %d\n", em_x11_fork_accept_child_pid(),
         em_x11_fork_accept_reaped_pid());
  printf("accept child exited %d code %d\n",
         em_x11_fork_accept_child_exited(), em_x11_fork_accept_child_code());
  printf("accept pipe bytes %d of %d\n", em_x11_fork_accept_read_bytes(),
         em_x11_fork_accept_payload_size());
  printf("accept pipe text %s", em_x11_fork_accept_text());
  return 0;
}
