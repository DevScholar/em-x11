// A program that starts another program. The child execs the inner program in
// a third instance, and this program waits for it and writes one byte more to
// the same descriptor. The inner program writes on the descriptor this program
// inherited, so the relay chain runs from the third instance through this one
// to the pipe the script instance holds. The nested exec takes a slot in this
// instance, not in the one that started this program.

#include <sys/wait.h>
#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void *prog_spawn_coro(int initial) __asm__("prog_spawn.coro");

static char inner_path[] = "/bin/inner";
static char *inner_arguments[] = {"inner", 0};
static char *inner_environment[] = {0};

int prog_spawn(int initial) {
  int child = fork();
  if (child == 0) {
    execve(inner_path, inner_arguments, inner_environment);
    return 127;
  }
  if (child < 0) {
    return 1;
  }
  int status = 0;
  waitpid(child, &status, 0);
  if (((status >> 8) & 0xff) != 0) {
    return 1;
  }
  return write(1, "!", 1) == 1 ? 0 : 1;
}

int em_x11_program_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_spawn_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_program_status(void) { return forkable_kernel_run_status(); }
