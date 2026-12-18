// The parent side of an exec with close on exec descriptors.
//
// The parent creates three pipes. The first pair is created by pipe2 with
// O_CLOEXEC, the second pair gets FD_CLOEXEC through fcntl, and the third pair
// stays open across an exec. The child moves the plain write end to descriptor
// 1 and execs into a second instance. Only descriptor 1 is inherited, so the
// host reports one exported descriptor, and the parent reads the message the
// new program writes.
//
// The result packs the byte count, the reaped pid and the child exit code. The
// message is 11 bytes and the child exits 7, so the parent returns
// 11 * 100 + 2 * 10 + 7 = 1127.

#include <fcntl.h>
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
static char *exec_environment[] = {"MODE=cloexec", 0};
static char read_buffer[64];

int prog_a(int initial) {
  int close_pair[2];
  if (pipe2(close_pair, O_CLOEXEC) != 0) {
    return -1;
  }
  int flag_pair[2];
  if (pipe(flag_pair) != 0) {
    return -2;
  }
  if (fcntl(flag_pair[0], F_SETFD, FD_CLOEXEC) != 0) {
    return -3;
  }
  if (fcntl(flag_pair[1], F_SETFD, FD_CLOEXEC) != 0) {
    return -4;
  }
  int plain_pair[2];
  if (pipe(plain_pair) != 0) {
    return -5;
  }

  int pid = fork();
  if (pid == 0) {
    close(plain_pair[0]);
    dup2(plain_pair[1], 1);
    close(plain_pair[1]);
    execve(exec_path, exec_arguments, exec_environment);
    return 99;
  }
  close(plain_pair[1]);
  int total = 0;
  int chunk = 0;
  while ((chunk = read(plain_pair[0], read_buffer, sizeof read_buffer)) > 0) {
    total += chunk;
  }
  close(plain_pair[0]);
  int status = -1;
  int reaped = waitpid(pid, &status, 0);
  return total * 100 + reaped * 10 + ((status >> 8) & 0xff);
}

int em_x11_cloexec_start(void) {
  forkable_kernel_init();
  void *root = prog_a_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_cloexec_status(void) { return forkable_kernel_run_status(); }

int em_x11_cloexec_finish(int code) {
  forkable_kernel_complete_exec(code);
  return forkable_kernel_resume();
}
