// The program that runs in the second instance.
//
// The reader asks fd 0 for three bytes while the pipe is empty and parks. The
// writer then fills the pipe with 200 bytes and parks on its next request. Both
// are parked on the same pipe, and one poll answer with both wake bits moves
// them together.
//
// The parent returns 24 when it reaped both children and the reader got its
// three bytes.

#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void forkable_suspend(void);
extern void *prog_both_child_coro(int initial) __asm__("prog_both_child.coro");

#define MESSAGE_SIZE 3
#define PAYLOAD_SIZE 200

static char payload[PAYLOAD_SIZE];

int prog_both_child(int initial) {
  forkable_suspend();
  // Every byte is the same, so a drain that takes the head of the pipe cannot
  // change what the reader checks. The count is what proves the reader woke.
  for (int index = 0; index < PAYLOAD_SIZE; index++) {
    payload[index] = 'a';
  }
  int reader = fork();
  if (reader == 0) {
    char buffer[MESSAGE_SIZE];
    int count = read(0, buffer, MESSAGE_SIZE);
    if (count != MESSAGE_SIZE) {
      return 50 + (count > 0 ? count : 0);
    }
    return buffer[0] == 'a' && buffer[1] == 'a' && buffer[2] == 'a' ? 60 : 61;
  }
  int writer = fork();
  if (writer == 0) {
    int total = 0;
    while (total < PAYLOAD_SIZE) {
      int chunk = write(1, payload + total, PAYLOAD_SIZE - total);
      if (chunk <= 0) {
        break;
      }
      total += chunk;
    }
    return total > 255 ? 255 : total;
  }
  int reader_status = 0;
  int writer_status = 0;
  int reaped = 0;
  if (waitpid(reader, &reader_status, 0) > 0) {
    reaped++;
  }
  if (waitpid(writer, &writer_status, 0) > 0) {
    reaped++;
  }
  int reader_code = (reader_status >> 8) & 0xff;
  return reaped * 10 + (reader_code == 60 ? 4 : 0);
}

int em_x11_child_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_both_child_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_child_status(void) { return forkable_kernel_run_status(); }
