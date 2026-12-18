#include <stdio.h>

extern int em_x11_libc_wait(void);
extern int em_x11_libc_waitpid(void);
extern int em_x11_libc_nohang(void);

int main(void) {
  printf("libc wait parent %d\n", em_x11_libc_wait());
  printf("libc waitpid parent %d\n", em_x11_libc_waitpid());
  printf("libc nohang parent %d\n", em_x11_libc_nohang());
  return 0;
}
