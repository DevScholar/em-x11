// The program that runs in the second instance.
//
// It forks two readers and each asks a different relayed descriptor for one byte.
// Both park, on two different pipe tokens, and one poll answer names both tokens
// so a single answer wakes the pair.

#include <sys/wait.h>
#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void forkable_suspend(void);
extern void *prog_two_p_child_coro(int initial) __asm__("prog_two_p_child.coro");

static int read_one(int fd) {
  char byte = 0;
  int count = read(fd, &byte, 1);
  if (count != 1) {
    return 50 + (count > 0 ? count : 0);
  }
  return byte == 'p' ? 60 : 61;
}

int prog_two_p_child(int initial) {
  forkable_suspend();
  int first = fork();
  if (first == 0) {
    return read_one(0);
  }
  int second = fork();
  if (second == 0) {
    return read_one(9);
  }
  int first_status = 0;
  int second_status = 0;
  int reaped = 0;
  if (waitpid(first, &first_status, 0) > 0) {
    reaped++;
  }
  if (waitpid(second, &second_status, 0) > 0) {
    reaped++;
  }
  int both = ((first_status >> 8) & 0xff) == 60 &&
                     ((second_status >> 8) & 0xff) == 60
                 ? 4
                 : 0;
  return reaped * 10 + both;
}

int em_x11_child_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_two_p_child_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_child_status(void) { return forkable_kernel_run_status(); }
