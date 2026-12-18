// The program that runs in the second instance.
//
// It forks two writers, and both write 200 bytes into the relayed descriptor. The
// parent pipe holds 128, so the first writer fills it and parks, and the second
// writer parks on its first request. One wake with the pipe token has to move
// both of them, which the host checks by counting the return value of the wake.
//
// The parent returns 24 when it reaped both writers with 200 bytes each.

#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void forkable_suspend(void);
extern void *prog_two_child_coro(int initial) __asm__("prog_two_child.coro");

#define PAYLOAD_SIZE 200
#define WRITER_EXIT 200

static char payload_a[PAYLOAD_SIZE];
static char payload_b[PAYLOAD_SIZE];

static int write_all(const char *bytes) {
  int total = 0;
  while (total < PAYLOAD_SIZE) {
    int chunk = write(1, bytes + total, PAYLOAD_SIZE - total);
    if (chunk <= 0) {
      break;
    }
    total += chunk;
  }
  return total;
}

int prog_two_child(int initial) {
  forkable_suspend();
  for (int index = 0; index < PAYLOAD_SIZE; index++) {
    payload_a[index] = 'a' + index % 26;
    payload_b[index] = 'A' + index % 26;
  }
  int first = fork();
  if (first == 0) {
    return write_all(payload_a);
  }
  int second = fork();
  if (second == 0) {
    return write_all(payload_b);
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
  int first_bytes = (first_status >> 8) & 0xff;
  int second_bytes = (second_status >> 8) & 0xff;
  int complete =
      first_bytes == WRITER_EXIT && second_bytes == WRITER_EXIT ? 4 : 0;
  return reaped * 10 + complete;
}

int em_x11_child_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_two_child_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_child_status(void) { return forkable_kernel_run_status(); }
