// A shell that starts one program and waits for it.
//
// The handover is the only thing this file does. Every wait and every pipe in the
// demo lives in the program it starts.

#include <unistd.h>

extern void microkernel_init(void);
extern int microkernel_run(void *root);
extern int microkernel_run_status(void);
extern int microkernel_resume(void);
extern void microkernel_complete_exec(int code);
extern void *prog_shell_coro(int initial) __asm__("prog_shell.coro");

static char command_path[] = "child";
static char *command_arguments[] = {"child", 0};
static char *command_environment[] = {0};

int prog_shell(int initial) {
  execve(command_path, command_arguments, command_environment);
  return 7;
}

int em_x11_shell_start(void) {
  microkernel_init();
  void *root = prog_shell_coro(0);
  return microkernel_run(root);
}

int em_x11_shell_status(void) { return microkernel_run_status(); }

// The host calls this after the program the shell started has finished, so the
// shell can record the exit code and end the wait.
int em_x11_shell_finish(int code) {
  microkernel_complete_exec(code);
  return microkernel_resume();
}
