// A signal from the first instance to the process that exec'd into the second.
//
// The parent creates two pipes, forks, and the child moves the ends to
// descriptor 0 and 1 and execs. The new program writes one byte, which the host
// carries into the output pipe, then blocks on a read of descriptor 0. The
// parent reads the byte and sends SIGUSR1 to the child. The child no longer has
// a slot in this instance, so the kernel hands the signal to the host, which
// delivers it into the second instance. There the handler runs and the parked
// read reports minus one with EINTR, and the new program writes its answer and
// exits 43.
//
// The result packs the two byte counts, the answer byte, the kill result, the
// reaped pid and the child status, which is
// 1 * 100000 + 1 * 10000 + 1 * 1000 + 0 + 2 * 10 + 43 = 111063.

#include <signal.h>
#include <stddef.h>
#include <sys/wait.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern int forkable_kernel_resume(void);
extern int forkable_kernel_run_status(void);
extern void forkable_kernel_complete_exec(int code);
extern void forkable_suspend(void);
extern void *prog_signal_coro(int initial) __asm__("prog_signal.coro");

static char child_path[] = "/bin/prog_b";
static char *child_arguments[] = {"prog_b", 0};
static char *child_environment[] = {"MODE=signal", 0};
static int input_pipe[2];
static int output_pipe[2];

int prog_signal(int initial) {
  forkable_suspend();
  if (pipe(input_pipe) != 0 || pipe(output_pipe) != 0) {
    return -1;
  }
  int pid = fork();
  if (pid == 0) {
    dup2(input_pipe[0], 0);
    dup2(output_pipe[1], 1);
    close(input_pipe[0]);
    close(input_pipe[1]);
    close(output_pipe[0]);
    close(output_pipe[1]);
    execve(child_path, child_arguments, child_environment);
    return 99;
  }
  close(input_pipe[0]);
  close(output_pipe[1]);

  char ready = 0;
  int ready_count = read(output_pipe[0], &ready, 1);
  int signal_result = kill(pid, SIGUSR1);
  char answer = 0;
  int answer_count = read(output_pipe[0], &answer, 1);
  close(output_pipe[0]);
  close(input_pipe[1]);
  int status = 0;
  int reaped = waitpid(pid, &status, 0);
  int child_status = reaped == pid ? (status >> 8) & 0xff : 0;
  return ready_count * 100000 + answer_count * 10000 +
         (answer == 'A' ? 1000 : 0) + (signal_result == 0 ? 0 : 50) +
         reaped * 10 + child_status;
}

int em_x11_signal_start(void) {
  forkable_kernel_init();
  void *root = prog_signal_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_signal_status(void) { return forkable_kernel_run_status(); }

int em_x11_signal_resume(void) { return forkable_kernel_resume(); }

int em_x11_signal_finish(int code) {
  forkable_kernel_complete_exec(code);
  return forkable_kernel_resume();
}
