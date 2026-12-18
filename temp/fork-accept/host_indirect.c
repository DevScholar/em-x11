// The host for the indirect call case. Strict mode stops the whole module at an
// indirect call that may reach a suspendable function, so this file is built on
// its own with the bounded pipeline instead of the strict one the rest of the
// suite uses. The call goes through a pointer, main keeps normal call
// semantics, and the callee runs to completion inside that call.
#include <stdio.h>

extern int em_x11_fork_accept_noreturn_direct(void);

int main(void) {
  int (*probe)(void) = em_x11_fork_accept_noreturn_direct;
  printf("accept noreturn indirect run %d\n", probe());
  printf("accept noreturn indirect returned\n");
  return 0;
}
