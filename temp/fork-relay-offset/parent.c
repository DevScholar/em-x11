// Parent side of the relay write offset demo.
//
// The parent makes a pipe, forks a reader that counts the bytes until the end of
// the stream, and forks a child that execs the new program with fd 1 on the
// write end. The new program runs in the second instance and its descriptor is
// relayed, so every write crosses the host. The parent reports the reader count
// divided by ten and the exit code of the new program.

#include <stddef.h>
#include <sys/wait.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern int forkable_kernel_resume(void);
extern int forkable_kernel_run_status(void);
extern void forkable_kernel_complete_exec(int code);
extern void forkable_suspend(void);
extern void *prog_relay_coro(int initial) __asm__("prog_relay.coro");

#define READ_CHUNK 64
#define READER_SCALE 10

static char child_path[] = "/bin/prog_b";
static char *child_arguments[] = {"prog_b", 0};
static char *child_environment[] = {"MODE=relay", 0};
static int output_pipe[2];

int prog_relay(int initial) {
  forkable_suspend();
  if (pipe(output_pipe) != 0) {
    return -1;
  }
  int reader = fork();
  if (reader == 0) {
    close(output_pipe[1]);
    char chunk[READ_CHUNK];
    int total = 0;
    int got = 0;
    while ((got = read(output_pipe[0], chunk, READ_CHUNK)) > 0) {
      total += got;
    }
    close(output_pipe[0]);
    return total / READER_SCALE;
  }
  int pid = fork();
  if (pid == 0) {
    dup2(output_pipe[1], 1);
    close(output_pipe[0]);
    close(output_pipe[1]);
    execve(child_path, child_arguments, child_environment);
    return 99;
  }
  close(output_pipe[0]);
  close(output_pipe[1]);

  int exec_status = 0;
  int reaped = waitpid(pid, &exec_status, 0);
  int reader_status = 0;
  int reader_reaped = waitpid(reader, &reader_status, 0);
  int reader_total =
      reader_reaped == reader ? (reader_status >> 8) & 0xff : 0;
  int exec_code = reaped == pid ? (exec_status >> 8) & 0xff : 0;
  return reader_total * 1000 + exec_code;
}

int em_x11_relay_start(void) {
  forkable_kernel_init();
  void *root = prog_relay_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_relay_status(void) { return forkable_kernel_run_status(); }

int em_x11_relay_resume(void) { return forkable_kernel_resume(); }

int em_x11_relay_finish(int code) {
  forkable_kernel_complete_exec(code);
  return forkable_kernel_resume();
}
