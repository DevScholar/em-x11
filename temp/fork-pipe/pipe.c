// A fork, a pipe and blocking reads and writes in one instance.
//
// The parent creates a pipe and forks. The child closes the read end and writes
// 200 bytes through a pipe that holds 128, so the second write blocks until the
// parent drains. The parent reads in 64 byte chunks, sees 200 bytes in four
// reads, then blocks again and gets zero because the child closed the write end
// and exited. The block on the write side and the EOF on the read side are both
// part of the result.

#include <stddef.h>
#include <sys/wait.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern void *prog_a_coro(int initial) __asm__("prog_a.coro");

#define PAYLOAD_SIZE 200
#define READ_CHUNK 64

static char payload[PAYLOAD_SIZE];
static char read_buffer[READ_CHUNK];

int prog_a(int initial) {
  int fds[2];
  if (pipe(fds) != 0) {
    return -1;
  }
  int pid = fork();
  if (pid == 0) {
    close(fds[0]);
    int written = 0;
    while (written < PAYLOAD_SIZE) {
      int chunk = write(fds[1], payload + written, PAYLOAD_SIZE - written);
      if (chunk <= 0) {
        break;
      }
      written += chunk;
    }
    close(fds[1]);
    return written;
  }
  close(fds[1]);
  int total = 0;
  int reads = 0;
  int chunk = 0;
  while ((chunk = read(fds[0], read_buffer, READ_CHUNK)) > 0) {
    total += chunk;
    reads++;
  }
  close(fds[0]);
  int status = -1;
  int reaped = waitpid(pid, &status, 0);
  return total * 100 + reads * 10 + ((status >> 8) & 0xff);
}

int em_x11_pipe_start(void) {
  for (int index = 0; index < PAYLOAD_SIZE; index++) {
    payload[index] = 'a' + index % 26;
  }
  forkable_kernel_init();
  void *root = prog_a_coro(0);
  return forkable_kernel_run(root);
}
