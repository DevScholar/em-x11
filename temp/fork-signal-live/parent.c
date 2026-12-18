// A signal into an instance that is in the middle of its own run.
//
// The parent creates a pipe, forks, and the child moves the write end to
// descriptor 1 and execs. The new program writes a readiness byte and then
// loops on the suspend marker. The host drives the second instance one turn at a
// time, so it can resume the parent between two turns. The parent reads the
// readiness byte and sends SIGUSR1 to the exec'd pid, the host carries the
// signal into the running instance, and the handler runs while the new program
// is still in its loop.
//
// The result packs the two byte counts, the answer byte, the reaped pid and the
// child status, which is 1 * 100000 + 1 * 10000 + 1 * 1000 + 2 * 10 + 46 =
// 111066.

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
extern void *prog_live_coro(int initial) __asm__("prog_live.coro");

static char child_path[] = "/bin/prog_b";
static char *child_arguments[] = {"prog_b", 0};
static char *child_environment[] = {"MODE=live", 0};
static int output_pipe[2];

int prog_live(int initial) {
  forkable_suspend();
  if (pipe(output_pipe) != 0) {
    return -1;
  }
  int pid = fork();
  if (pid == 0) {
    dup2(output_pipe[1], 1);
    close(output_pipe[0]);
    close(output_pipe[1]);
    execve(child_path, child_arguments, child_environment);
    return 99;
  }
  close(output_pipe[1]);

  char ready = 0;
  int ready_count = read(output_pipe[0], &ready, 1);
  int signal_result = kill(pid, SIGUSR1);
  char answer = 0;
  int answer_count = read(output_pipe[0], &answer, 1);
  close(output_pipe[0]);
  int status = 0;
  int reaped = waitpid(pid, &status, 0);
  int child_status = reaped == pid ? (status >> 8) & 0xff : 0;
  return ready_count * 100000 + answer_count * 10000 +
         (answer == 'A' ? 1000 : 0) + (signal_result == 0 ? 0 : 50) +
         reaped * 10 + child_status;
}

int em_x11_live_start(void) {
  forkable_kernel_init();
  void *root = prog_live_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_live_status(void) { return forkable_kernel_run_status(); }

int em_x11_live_resume(void) { return forkable_kernel_resume(); }

int em_x11_live_finish(int code) {
  forkable_kernel_complete_exec(code);
  return forkable_kernel_resume();
}
