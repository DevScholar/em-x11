// SA_RESTART after a partial write keeps the offset.
//
// The payload is 200 bytes and the pipe holds 128, so a blocking write moves
// 128 bytes and then parks. The child reads 64 bytes and sends a signal, which
// arrives while the write is parked.
//
// The first phase installs the handler with SA_RESTART. The write is reissued
// from byte 128 and completes, returning 200, and the reader sees 200 bytes.
// The second phase installs the handler without the flag. The same write reports
// 128 with EINTR, and a second write moves the remaining 72, so the reader again
// sees 200 bytes.
//
// A restart that rewrote from byte zero would duplicate the first 128 bytes and
// the reader would report 328. The packed result is
// 1 * 1000000 + 1 * 100000 + 1 * 10000 + 20 * 100 + 20 = 1112020, where 20 is
// 200 bytes divided by ten, the value the reader children exit with.

#include <errno.h>
#include <signal.h>
#include <stddef.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern void forkable_suspend(void);
extern void *prog_offset_coro(int initial) __asm__("prog_offset.coro");

#define PAYLOAD_SIZE 200
#define CHUNK_SIZE 64
#define FIRST_PARTIAL 128
#define READER_SCALE 10

static char payload[PAYLOAD_SIZE];

static void on_restart_signal(int number) { (void)number; }

static void on_plain_signal(int number) { (void)number; }

int prog_offset(int initial) {
  forkable_suspend();
  for (int index = 0; index < PAYLOAD_SIZE; index++) {
    payload[index] = 'a' + index % 26;
  }

  struct sigaction restart_action;
  memset(&restart_action, 0, sizeof restart_action);
  restart_action.sa_handler = on_restart_signal;
  restart_action.sa_flags = SA_RESTART;
  sigemptyset(&restart_action.sa_mask);
  struct sigaction plain_action;
  memset(&plain_action, 0, sizeof plain_action);
  plain_action.sa_handler = on_plain_signal;
  plain_action.sa_flags = 0;
  sigemptyset(&plain_action.sa_mask);
  if (sigaction(SIGUSR1, &restart_action, 0) != 0 ||
      sigaction(SIGUSR2, &plain_action, 0) != 0) {
    return -2;
  }

  int signal_numbers[2];
  signal_numbers[0] = SIGUSR1;
  signal_numbers[1] = SIGUSR2;
  int first_results[2];
  int first_errnos[2];
  int reader_totals[2];
  first_results[0] = 0;
  first_results[1] = 0;
  first_errnos[0] = 0;
  first_errnos[1] = 0;
  reader_totals[0] = 0;
  reader_totals[1] = 0;

  for (int phase = 0; phase < 2; phase++) {
    int fds[2];
    if (pipe(fds) != 0) {
      return -3;
    }
    int pid = fork();
    if (pid == 0) {
      close(fds[1]);
      char chunk[CHUNK_SIZE];
      int total = 0;
      int first = read(fds[0], chunk, CHUNK_SIZE);
      if (first > 0) {
        total += first;
      }
      // The writer is parked on a full pipe at this point, so the signal lands
      // inside the write.
      kill(1, signal_numbers[phase]);
      int got = 0;
      while ((got = read(fds[0], chunk, CHUNK_SIZE)) > 0) {
        total += got;
      }
      close(fds[0]);
      return total / READER_SCALE;
    }
    close(fds[0]);
    int written = 0;
    int attempt = 0;
    while (written < PAYLOAD_SIZE) {
      errno = 0;
      int chunk = write(fds[1], payload + written, PAYLOAD_SIZE - written);
      if (attempt == 0) {
        first_results[phase] = chunk;
        first_errnos[phase] = errno;
      }
      attempt++;
      if (chunk <= 0) {
        break;
      }
      written += chunk;
    }
    close(fds[1]);
    int status = 0;
    int reaped = waitpid(pid, &status, 0) > 0 ? 1 : 0;
    reader_totals[phase] = reaped ? (status >> 8) & 0xff : 0;
  }

  int restart_full = first_results[0] == PAYLOAD_SIZE ? 1 : 0;
  // The interrupted write reports the bytes it already moved, so the value is
  // between one and the payload size, never zero and never the whole buffer.
  int plain_partial = first_results[1] > 0 && first_results[1] < PAYLOAD_SIZE &&
                              first_errnos[1] == EINTR
                          ? 1
                          : 0;
  int readers_ok =
      reader_totals[0] == PAYLOAD_SIZE / READER_SCALE &&
              reader_totals[1] == PAYLOAD_SIZE / READER_SCALE
          ? 1
          : 0;
  return restart_full * 1000000 + plain_partial * 100000 +
         readers_ok * 10000 + reader_totals[0] * 100 + reader_totals[1];
}

int em_x11_offset_start(void) {
  forkable_kernel_init();
  void *root = prog_offset_coro(0);
  return forkable_kernel_run(root);
}
