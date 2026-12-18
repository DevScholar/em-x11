// kill, raise and a signal handler across fork.
//
// The parent creates three pipes and one child per pipe. The first child blocks
// on a read and the parent sends SIGTERM, so the default action ends it and the
// wait status carries 15 in the low byte. The second child ignores SIGTERM and
// raises it itself, then reads one byte and exits 3. The third child installs a
// handler for SIGUSR1 and blocks on a read. The parent sends SIGUSR1, the
// handler runs and the read returns minus one, so the child exits 41. Before it
// returns the third child sends SIGUSR2 to the parent, whose own handler runs
// while it waits for the child and makes the wait return minus one once.
//
// The result packs one parent handler hit, the signal that ended the first
// child, the second child code and the third child code, which is
// 1 * 1000000 + 15 * 10000 + 3 * 100 + 43 = 1150343. The third child adds two
// for the EINTR errno.

#include <errno.h>
#include <signal.h>
#include <stddef.h>
#include <sys/wait.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern void forkable_suspend(void);
extern void *prog_signals_coro(int initial) __asm__("prog_signals.coro");

static int child_handler_hits;
static int parent_handler_hits;
static int default_pipe[2];
static int ignore_pipe[2];
static int handler_pipe[2];

static void on_user_signal(int number) {
  (void)number;
  child_handler_hits++;
}

static void on_parent_signal(int number) {
  (void)number;
  parent_handler_hits++;
}

int prog_signals(int initial) {
  forkable_suspend();
  if (pipe(default_pipe) != 0 || pipe(ignore_pipe) != 0 ||
      pipe(handler_pipe) != 0) {
    return -1;
  }
  signal(SIGUSR2, on_parent_signal);

  int default_child = fork();
  if (default_child == 0) {
    char byte = 0;
    read(default_pipe[0], &byte, 1);
    return 61;
  }

  int ignore_child = fork();
  if (ignore_child == 0) {
    signal(SIGTERM, SIG_IGN);
    raise(SIGTERM);
    char byte = 0;
    int read_count = read(ignore_pipe[0], &byte, 1);
    return read_count == 1 ? 3 : 63;
  }

  int handler_child = fork();
  if (handler_child == 0) {
    signal(SIGUSR1, on_user_signal);
    char byte = 0;
    int read_count = read(handler_pipe[0], &byte, 1);
    if (read_count != -1) {
      return 64;
    }
    // An interrupted call reports minus one and sets EINTR, the way a real
    // kernel does it.
    int interrupted = errno == EINTR ? 2 : 0;
    // The first process is pid 1 in this kernel, so a child can address its
    // parent without a getppid call.
    kill(1, SIGUSR2);
    return 40 + child_handler_hits + interrupted;
  }

  int terminated = 0;
  int ignored = 0;
  int handled = 0;

  kill(default_child, SIGTERM);
  int default_status = 0;
  if (waitpid(default_child, &default_status, 0) == default_child) {
    // A child that dies from a signal carries the number in the low byte, which
    // is what WTERMSIG reads. The high byte form is the shell convention of 128
    // plus the number and it belongs to the shell, not to the wait status.
    terminated = WTERMSIG(default_status);
  }

  kill(ignore_child, SIGTERM);
  if (write(ignore_pipe[1], "x", 1) == 1) {
    close(ignore_pipe[1]);
  }
  int ignore_status = 0;
  if (waitpid(ignore_child, &ignore_status, 0) == ignore_child) {
    ignored = (ignore_status >> 8) & 0xff;
  }

  kill(handler_child, SIGUSR1);
  int handler_status = 0;
  int handler_result = waitpid(handler_child, &handler_status, 0);
  // The child signals the parent while this wait is parked, so the first wait
  // returns minus one and the second one collects the child.
  if (handler_result == -1) {
    handler_result = waitpid(handler_child, &handler_status, 0);
  }
  if (handler_result == handler_child) {
    handled = (handler_status >> 8) & 0xff;
  }
  return parent_handler_hits * 1000000 + terminated * 10000 + ignored * 100 +
         handled;
}

int em_x11_signals_start(void) {
  forkable_kernel_init();
  void *root = prog_signals_coro(0);
  return forkable_kernel_run(root);
}
