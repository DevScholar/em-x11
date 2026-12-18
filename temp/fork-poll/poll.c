// Two children chained by a pipe, with the parent waiting through poll and
// select.
//
// The parent creates two pipes and forks twice. The producer writes five bytes
// into the stage pipe, the filter reads them, raises them to upper case and
// writes the result into the result pipe. The parent polls the result pipe for
// data, reads it, then selects for the end of the stream and gets zero.
//
// The first part of the program checks O_NONBLOCK on a pipe that still has a
// writer and no data. The read must return minus one and the zero timeout
// select must report nothing ready.
//
// The result packs the probe, the number of reaped children, the byte count,
// the end of stream and the poll result. One probe, two children, five bytes,
// a zero read at the end and one ready poll give
// 1 * 10000 + 2 * 1000 + 5 * 100 + 1 * 10 + 1 = 12511.

#include <fcntl.h>
#include <poll.h>
#include <stddef.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern void forkable_suspend(void);
extern void *prog_poll_coro(int initial) __asm__("prog_poll.coro");

#define MESSAGE_SIZE 5
#define MESSAGE_CAPACITY 8

static int stage_pipe[2];
static int result_pipe[2];

int prog_poll(int initial) {
  forkable_suspend();
  int probe_result = 0;
  int probe[2];
  if (pipe(probe) == 0) {
    char byte = 0;
    fcntl(probe[0], F_SETFL, O_NONBLOCK);
    int empty = read(probe[0], &byte, 1);
    int flags = fcntl(probe[0], F_GETFL);
    fd_set probe_set;
    FD_ZERO(&probe_set);
    FD_SET(probe[0], &probe_set);
    struct timeval no_wait;
    no_wait.tv_sec = 0;
    no_wait.tv_usec = 0;
    int selected = select(probe[0] + 1, &probe_set, 0, 0, &no_wait);
    close(probe[0]);
    close(probe[1]);
    if (empty == -1 && (flags & O_NONBLOCK) != 0 && selected == 0) {
      probe_result = 1;
    }
  }

  if (pipe(stage_pipe) != 0) {
    return -1;
  }
  if (pipe(result_pipe) != 0) {
    return -1;
  }
  int producer = fork();
  if (producer == 0) {
    close(stage_pipe[0]);
    close(result_pipe[0]);
    close(result_pipe[1]);
    int written = write(stage_pipe[1], "hello", MESSAGE_SIZE);
    close(stage_pipe[1]);
    return written == MESSAGE_SIZE ? 100 : 50;
  }
  int filter = fork();
  if (filter == 0) {
    close(stage_pipe[1]);
    close(result_pipe[0]);
    char text[MESSAGE_CAPACITY];
    int got = 0;
    while (got < MESSAGE_CAPACITY) {
      int chunk = read(stage_pipe[0], text + got, MESSAGE_CAPACITY - got);
      if (chunk <= 0) {
        break;
      }
      got += chunk;
    }
    close(stage_pipe[0]);
    for (int index = 0; index < got; index++) {
      if (text[index] >= 'a' && text[index] <= 'z') {
        text[index] = (char)(text[index] - ('a' - 'A'));
      }
    }
    int written = write(result_pipe[1], text, got);
    close(result_pipe[1]);
    return written;
  }
  close(stage_pipe[0]);
  close(stage_pipe[1]);
  close(result_pipe[1]);

  struct pollfd entry;
  entry.fd = result_pipe[0];
  entry.events = POLLIN;
  entry.revents = 0;
  int ready = poll(&entry, 1, -1);
  char message[MESSAGE_CAPACITY];
  int got = ready > 0 ? read(result_pipe[0], message, MESSAGE_CAPACITY) : -1;

  fd_set result_set;
  FD_ZERO(&result_set);
  FD_SET(result_pipe[0], &result_set);
  struct timeval long_wait;
  long_wait.tv_sec = 5;
  long_wait.tv_usec = 0;
  int selected = select(result_pipe[0] + 1, &result_set, 0, 0, &long_wait);
  char tail = 0;
  int closed = selected > 0 ? read(result_pipe[0], &tail, 1) : -2;
  close(result_pipe[0]);

  int producer_status = 0;
  int filter_status = 0;
  int reaped = 0;
  if (waitpid(producer, &producer_status, 0) > 0) {
    reaped++;
  }
  if (waitpid(filter, &filter_status, 0) > 0) {
    reaped++;
  }
  return probe_result * 10000 + reaped * 1000 + got * 100 +
         (closed == 0 ? 10 : 0) + (ready > 0 ? 1 : 0);}

int em_x11_poll_start(void) {
  forkable_kernel_init();
  void *root = prog_poll_coro(0);
  return forkable_kernel_run(root);
}
