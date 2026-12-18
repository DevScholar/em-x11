// The program that runs in the second instance.
//
// It forks three children. One reads fd 0, one reads fd 9 and one writes fd 1, so
// three different pipes hold a parked process. The host answers one turn with a
// writer field for the first pipe and reader fields for the other two.

#include <sys/wait.h>
#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void forkable_suspend(void);
extern void *prog_three_p_child_coro(int initial)
    __asm__("prog_three_p_child.coro");

static int read_word(int fd) {
  char buffer[4];
  int count = read(fd, buffer, 4);
  if (count != 4) {
    return 50 + (count > 0 ? count : 0);
  }
  return buffer[0] == 'p' && buffer[3] == 'p' ? 60 : 51;
}

static int write_word(int fd) {
  char buffer[4] = {'w', 'x', 'y', 'z'};
  int count = write(fd, buffer, 4);
  return count == 4 ? 61 : 52;
}

int prog_three_p_child(int initial) {
  forkable_suspend();
  int writer = fork();
  if (writer == 0) {
    return write_word(1);
  }
  int first = fork();
  if (first == 0) {
    return read_word(0);
  }
  int second = fork();
  if (second == 0) {
    return read_word(9);
  }
  int statuses[3] = {0, 0, 0};
  int children[3] = {writer, first, second};
  int reaped = 0;
  int matches = 0;
  for (int i = 0; i < 3; i++) {
    if (waitpid(children[i], &statuses[i], 0) > 0) {
      reaped++;
      int code = (statuses[i] >> 8) & 0xff;
      if (code == 60 || code == 61) {
        matches++;
      }
    }
  }
  return reaped * 10 + matches;
}

int em_x11_child_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_three_p_child_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_child_status(void) { return forkable_kernel_run_status(); }
