// pipe2 with open flags and SIGPIPE on a broken pipe.
//
// The first part creates a nonblocking pair with pipe2 and reads it empty, which
// returns minus one instead of parking. The second part closes the read end and
// forks twice. The first child writes into the pipe with no reader, so the
// default SIGPIPE action ends it with 141. The second child ignores SIGPIPE
// first, so its write returns minus one and it exits 7.
//
// The result packs one probe, two reaped children, 141 and 7, which is
// 1 * 100000 + 2 * 10000 + 141 * 100 + 7 = 134107.

#include <fcntl.h>
#include <signal.h>
#include <stddef.h>
#include <sys/wait.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern void forkable_suspend(void);
extern void *prog_sigpipe_coro(int initial) __asm__("prog_sigpipe.coro");

static int probe_pipe[2];
static int broken_pipe[2];

int prog_sigpipe(int initial) {
  forkable_suspend();
  int probe_result = 0;
  if (pipe2(probe_pipe, O_NONBLOCK) == 0) {
    char byte = 0;
    int empty = read(probe_pipe[0], &byte, 1);
    int written = write(probe_pipe[1], "ab", 2);
    close(probe_pipe[0]);
    close(probe_pipe[1]);
    if (empty == -1 && written == 2) {
      probe_result = 1;
    }
  }

  if (pipe(broken_pipe) != 0) {
    return -1;
  }
  close(broken_pipe[0]);
  int victim = fork();
  if (victim == 0) {
    int written = write(broken_pipe[1], "x", 1);
    close(broken_pipe[1]);
    return written == -1 ? 8 : 9;
  }
  int tolerant = fork();
  if (tolerant == 0) {
    signal(SIGPIPE, SIG_IGN);
    int written = write(broken_pipe[1], "x", 1);
    close(broken_pipe[1]);
    return written == -1 ? 7 : 6;
  }
  close(broken_pipe[1]);
  int victim_status = 0;
  int tolerant_status = 0;
  int reaped = 0;
  if (waitpid(victim, &victim_status, 0) > 0) {
    reaped++;
  }
  if (waitpid(tolerant, &tolerant_status, 0) > 0) {
    reaped++;
  }
  return probe_result * 100000 + reaped * 10000 +
         ((victim_status >> 8) & 0xff) * 100 + ((tolerant_status >> 8) & 0xff);
}

int em_x11_sigpipe_start(void) {
  forkable_kernel_init();
  void *root = prog_sigpipe_coro(0);
  return forkable_kernel_run(root);
}
