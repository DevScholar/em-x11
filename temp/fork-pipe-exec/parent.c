// The parent side of a fork, a pipe, a dup2 and an execve into a second
// instance.
//
// The parent creates a pipe and forks. The child closes the read end, moves the
// write end to descriptor 1 and execs `/bin/prog_b`. The write end is inherited
// across the exec, so the new program writes its message to descriptor 1 and
// the bytes arrive in the pipe that the parent is reading. The parent reads
// until the stream ends and then reaps the child.
//
// The result packs the byte count, the reaped pid and the child exit code. The
// message is 11 bytes, the child exits 7, so the parent returns
// 11 * 100 + 2 * 10 + 7 = 1127.

#include <stddef.h>
#include <sys/wait.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern int forkable_kernel_resume(void);
extern int forkable_kernel_run_status(void);
extern void forkable_kernel_complete_exec(int code);
extern void *prog_a_coro(int initial) __asm__("prog_a.coro");

static char exec_path[] = "/bin/prog_b";
static char *exec_arguments[] = {"prog_b", 0};
static char *exec_environment[] = {"MODE=pipe", 0};
static char read_buffer[64];
static int program_counter = 0;

int prog_a(int initial) {
  int fds[2];
  if (pipe(fds) != 0) {
    return -1;
  }
  program_counter = 11;
  int pid = fork();
  if (pid == 0) {
    close(fds[0]);
    dup2(fds[1], 1);
    close(fds[1]);
    execve(exec_path, exec_arguments, exec_environment);
    return 99;
  }
  close(fds[1]);
  int total = 0;
  int chunk = 0;
  while ((chunk = read(fds[0], read_buffer, sizeof read_buffer)) > 0) {
    total += chunk;
  }
  close(fds[0]);
  int status = -1;
  int reaped = waitpid(pid, &status, 0);
  return total * 100 + reaped * 10 + ((status >> 8) & 0xff);
}

int em_x11_exec_start(void) {
  forkable_kernel_init();
  void *root = prog_a_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_exec_status(void) { return forkable_kernel_run_status(); }

int em_x11_exec_finish(int code) {
  forkable_kernel_complete_exec(code);
  return forkable_kernel_resume();
}
