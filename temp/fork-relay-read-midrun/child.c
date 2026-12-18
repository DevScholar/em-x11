// The program that runs in the second instance.
//
// It forks a reader that asks a relayed descriptor for five bytes, and the parent
// then spends six turns in a suspend loop. The reader has nothing to read, so it
// parks. The host poll hook fires during the parent loop, and its wake moves the
// reader while the instance is still running, not between two host calls.
//
// The parent returns the exit code of the reader, which is 55 when it read the
// expected word.

#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void forkable_suspend(void);
extern void *prog_mid_child_coro(int initial) __asm__("prog_mid_child.coro");

#define MESSAGE_SIZE 5
#define LOOP_ROUNDS 6

static char word[MESSAGE_SIZE] = "hello";
static char buffer[MESSAGE_SIZE + 1];

int prog_mid_child(int initial) {
  forkable_suspend();
  int pid = fork();
  if (pid == 0) {
    int count = read(0, buffer, MESSAGE_SIZE);
    buffer[MESSAGE_SIZE] = 0;
    if (count != MESSAGE_SIZE) {
      return 50 + (count > 0 ? count : 0);
    }
    return memcmp(buffer, word, MESSAGE_SIZE) == 0 ? 55 : 60;
  }
  for (int round = 0; round < LOOP_ROUNDS; round++) {
    forkable_suspend();
  }
  int status = 0;
  int reaped = waitpid(pid, &status, 0) > 0 ? 1 : 0;
  return reaped ? (status >> 8) & 0xff : 0;
}

int em_x11_child_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_mid_child_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_child_status(void) { return forkable_kernel_run_status(); }
