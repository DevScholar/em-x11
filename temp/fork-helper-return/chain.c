// A forked child returns the result of a suspendable helper, with two children
// in a chain.
//
// Both children return the value of their helper, and both helpers park on
// descriptor work. The producer writes five bytes and returns 200, the filter
// reads them and returns 100 plus the byte count. The parent reaps both, so the
// result packs two reaped children, 200 and 105. Before the child frame fix
// both children exited zero.

#include <stddef.h>
#include <sys/wait.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern void forkable_suspend(void);
extern void *prog_chain_coro(int initial) __asm__("prog_chain.coro");

static int data_pipe[2];
static char read_buffer[8];

static int run_producer(void) {
  close(data_pipe[0]);
  int written = write(data_pipe[1], "hello", 5);
  close(data_pipe[1]);
  return 200 + (written == 5 ? 0 : 1);
}

static int run_filter(void) {
  close(data_pipe[1]);
  int got = 0;
  int chunk = 0;
  while ((chunk = read(data_pipe[0], read_buffer + got, 8 - got)) > 0) {
    got += chunk;
  }
  close(data_pipe[0]);
  return 100 + got;
}

int prog_chain(int initial) {
  forkable_suspend();
  if (pipe(data_pipe) != 0) {
    return -1;
  }
  int producer = fork();
  if (producer == 0) {
    return run_producer();
  }
  int filter = fork();
  if (filter == 0) {
    return run_filter();
  }
  close(data_pipe[1]);
  int total = 0;
  int chunk = 0;
  while ((chunk = read(data_pipe[0], read_buffer, 8)) > 0) {
    total += chunk;
  }
  close(data_pipe[0]);
  int producer_status = 0;
  int filter_status = 0;
  int reaped = 0;
  if (waitpid(producer, &producer_status, 0) > 0) {
    reaped++;
  }
  if (waitpid(filter, &filter_status, 0) > 0) {
    reaped++;
  }
  return reaped * 10000 + ((producer_status >> 8) & 0xff) * 100 +
         ((filter_status >> 8) & 0xff);
}

int em_x11_chain_start(void) {
  forkable_kernel_init();
  void *root = prog_chain_coro(0);
  return forkable_kernel_run(root);
}
