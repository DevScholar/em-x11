// The fork acceptance demo, one fork, one pipe, one wait.
//
// The parent creates a pipe and forks. The child closes the read end, writes a
// known payload, closes the write end and leaves with a code the parent checks.
// The parent drains the pipe, waits for the child and prints the status and the
// bytes it read. This is the smallest program that calls fork, pipe and waitpid
// for real, so it is the entry the team acceptance uses.

#include <stddef.h>
#include <sys/wait.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern void *accept_main_coro(int initial) __asm__("accept_main.coro");

#define CHILD_EXIT_CODE 42
#define ACCEPT_BUFFER_SIZE 64

static const char payload[] = "EMX11 fork acceptance\n";

static char read_buffer[ACCEPT_BUFFER_SIZE];
static int accept_payload_size;
static int accept_read_bytes;
static int accept_child_pid;
static int accept_reaped_pid;
static int accept_child_status;

int accept_main(int initial) {
  int fds[2];
  if (pipe(fds) != 0) {
    return 1;
  }
  int pid = fork();
  if (pid == 0) {
    close(fds[0]);
    int written = 0;
    int size = (int)(sizeof(payload) - 1);
    while (written < size) {
      int chunk = write(fds[1], payload + written, size - written);
      if (chunk <= 0) {
        break;
      }
      written += chunk;
    }
    close(fds[1]);
    return CHILD_EXIT_CODE;
  }
  if (pid < 0) {
    return 2;
  }
  accept_child_pid = pid;
  close(fds[1]);
  int total = 0;
  int chunk = 0;
  while ((chunk = read(fds[0], read_buffer + total,
                       ACCEPT_BUFFER_SIZE - total)) > 0) {
    total += chunk;
  }
  close(fds[0]);
  accept_read_bytes = total;
  int status = 0;
  accept_reaped_pid = waitpid(pid, &status, 0);
  accept_child_status = status;
  return 0;
}

int em_x11_fork_accept_start(void) {
  accept_payload_size = (int)(sizeof(payload) - 1);
  forkable_kernel_init();
  void *root = accept_main_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_fork_accept_payload_size(void) { return accept_payload_size; }
int em_x11_fork_accept_read_bytes(void) { return accept_read_bytes; }
int em_x11_fork_accept_child_pid(void) { return accept_child_pid; }
int em_x11_fork_accept_reaped_pid(void) { return accept_reaped_pid; }
int em_x11_fork_accept_child_code(void) { return (accept_child_status >> 8) & 0xff; }
int em_x11_fork_accept_child_exited(void) { return WIFEXITED(accept_child_status); }
const char *em_x11_fork_accept_text(void) { return read_buffer; }
