/*
 * poll() probe for apps/tcldide/runtime/tcl-poll.c.
 *
 * tcl-poll.c is the Tcl-only copy of the poll/select override. It used to
 * carry its own 5 ms sleep loop; it now delegates to the wait core, so a
 * producer wake has to end a blocking poll the same way it ends a wait in
 * the library build. A pipe gives the probe one fd that becomes readable
 * on demand, which is the shape of Tcl's notifier trigger.
 *
 * Built into probe-jspi only. Not part of the library.
 */

#include "wait_core.h"

#include <emscripten.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

static int g_pipe[2] = {-1, -1};

EMSCRIPTEN_KEEPALIVE
int probe_poll_open(void) {
  if (g_pipe[0] >= 0)
    return 0;
  return pipe(g_pipe) == 0 ? 0 : -1;
}

/* Blocking poll on the read end. Returns the ready count, 0 on timeout. */
EMSCRIPTEN_KEEPALIVE
int probe_poll_ready(int timeout_ms) {
  if (g_pipe[0] < 0)
    return -1;
  struct pollfd entry = {g_pipe[0], POLLIN, 0};
  return poll(&entry, 1, timeout_ms);
}

/* The producer side: queue one byte, then signal the wait core exactly as
 * em_x11_event_queue_push does. Without the wake the poll would only
 * notice the byte when its interval expired. Returns the byte count the
 * write accepted, or -1. */
EMSCRIPTEN_KEEPALIVE
int probe_poll_push(void) {
  int written = -1;
  if (g_pipe[1] >= 0) {
    char byte = 'x';
    written = (int)write(g_pipe[1], &byte, 1);
  }
  em_x11_wait_wake();
  return written;
}

EMSCRIPTEN_KEEPALIVE
int probe_poll_fds(void) {
  return g_pipe[0] | (g_pipe[1] << 16);
}

/* Non-blocking readiness check with the same poll() the wait uses. */
EMSCRIPTEN_KEEPALIVE
int probe_poll_now(void) {
  if (g_pipe[0] < 0)
    return -1;
  struct pollfd entry = {g_pipe[0], POLLIN, 0};
  return poll(&entry, 1, 0);
}

/* Drop whatever is queued so the next poll starts from an empty pipe. */
EMSCRIPTEN_KEEPALIVE
int probe_poll_drain(void) {
  if (g_pipe[0] < 0)
    return -1;
  char buffer[64];
  int total = 0;
  for (;;) {
    ssize_t got = read(g_pipe[0], buffer, sizeof(buffer));
    if (got <= 0)
      break;
    total += (int)got;
  }
  return total;
}

/* ---- the byte the readiness probe used to drop -------------------------
 *
 * An Emscripten pipe answers FIONREAD with EINVAL, so tcl-poll.c always
 * takes the fallback that reads one byte to learn whether the fd is
 * readable. Before the pushback that byte never reached the reader, which
 * for Tcl means the first byte of a channel read after select() is missing.
 *
 * Each round writes one pattern, probes readiness, then reads the channel
 * the way Tcl does and compares. A negative result is the byte count the
 * reader recovered, so a round that lost a byte reports -5 instead of 6,
 * and a round that returned the probed byte out of order also reports -6.
 */

#define PROBE_TEXT "abcdef"
#define PROBE_TEXT_LEN 6

/* Copy of the pre-pushback fallback. Kept here so the suite measures the old
 * loss in the same run as the fixed path, on this toolchain. */
static int probe_lossy_readable(int fd) {
  int flags = fcntl(fd, F_GETFL, 0);
  if (flags == -1)
    return -1;
  char byte;
  if (!(flags & O_NONBLOCK))
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
  ssize_t n = read(fd, &byte, 1);
  if (!(flags & O_NONBLOCK))
    fcntl(fd, F_SETFL, flags);
  if (n > 0) return 1;
  if (n == 0) return 2;
  return 0;
}

static int probe_write_text(void) {
  ssize_t written = write(g_pipe[1], PROBE_TEXT, PROBE_TEXT_LEN);
  return written == PROBE_TEXT_LEN ? 0 : -1;
}

static int probe_read_compare(void) {
  char buffer[64];
  int total = 0;
  while (total < (int)sizeof(buffer)) {
    ssize_t got = read(g_pipe[0], buffer + total, (size_t)((int)sizeof(buffer) - total));
    if (got <= 0)
      break;
    total += (int)got;
  }
  if (total != PROBE_TEXT_LEN)
    return -total;
  for (int index = 0; index < total; index++) {
    if (buffer[index] != PROBE_TEXT[index])
      return -total;
  }
  return total;
}

/* Old path: the probe consumes a byte and drops it. */
EMSCRIPTEN_KEEPALIVE
int probe_poll_lossy_round(void) {
  if (g_pipe[0] < 0 || g_pipe[1] < 0)
    return -1;
  if (probe_write_text() != 0)
    return -1;
  probe_lossy_readable(g_pipe[0]);
  return probe_read_compare();
}

/* Fixed path through poll(). Repeating the probe proves a second pass finds
 * the kept byte instead of consuming another one. */
EMSCRIPTEN_KEEPALIVE
int probe_poll_fixed_round(int repeats) {
  if (g_pipe[0] < 0 || g_pipe[1] < 0)
    return -1;
  if (probe_write_text() != 0)
    return -1;
  struct pollfd entry = {g_pipe[0], POLLIN, 0};
  for (int pass = 0; pass < repeats; pass++) {
    entry.revents = 0;
    if (poll(&entry, 1, 0) != 1 || !(entry.revents & POLLIN))
      return -1;
  }
  return probe_read_compare();
}

/* Same shape through select(), which is the call Tcl's notifier makes. */
EMSCRIPTEN_KEEPALIVE
int probe_poll_select_round(int repeats) {
  if (g_pipe[0] < 0 || g_pipe[1] < 0)
    return -1;
  if (probe_write_text() != 0)
    return -1;
  for (int pass = 0; pass < repeats; pass++) {
    fd_set readfds;
    FD_ZERO(&readfds);
    FD_SET(g_pipe[0], &readfds);
    struct timeval timeout = {0, 0};
    if (select(g_pipe[0] + 1, &readfds, NULL, NULL, &timeout) != 1)
      return -1;
  }
  return probe_read_compare();
}

EMSCRIPTEN_KEEPALIVE
int probe_poll_rounds(void) { return (int)em_x11_wait_round_count(); }

/* ---- EOF and the fd-keyed pushback slot --------------------------------
 *
 * The slot holds one probed byte per fd number. Two cases matter here.
 *
 * The writer closes while the probe holds the last byte. The reader must
 * get that byte, and the next check must already report EOF, so the read
 * that follows returns 0 without an extra data round. An Emscripten pipe
 * cannot show this: libpipefs answers an empty read with EAGAIN and never
 * reports EOF when the write end goes away. A MEMFS file does return 0 at
 * the end, and it also takes the fallback because FS.ioctl answers
 * FIONREAD with ENOTTY, so the two files below use the same probe path as
 * a pipe.
 *
 * A descriptor is closed with a probed byte still pending and the number is
 * handed to the next open. The close hook has to drop the byte, or the
 * reader takes it from the dead stream and reaches EOF one read later. The
 * test depends on the lowest free number coming back, so it checks the
 * reuse and reports -5 when the numbers do not match instead of claiming a
 * pass it did not measure. */

#define PROBE_EOF_PATH "/tmp/tcl-poll-eof"
#define PROBE_CLOSE_PATH "/tmp/tcl-poll-close"
#define PROBE_DUP2_PATH "/tmp/tcl-poll-dup2"

static int g_eof_revents;
static int g_eof_read;
static int g_close_reused;
static int g_close_revents;
static int g_close_read;
static int g_dup2_reused;
static int g_dup2_revents;
static int g_dup2_read;

EMSCRIPTEN_KEEPALIVE
int probe_poll_eof_revents(void) { return g_eof_revents; }

EMSCRIPTEN_KEEPALIVE
int probe_poll_eof_read(void) { return g_eof_read; }

EMSCRIPTEN_KEEPALIVE
int probe_poll_close_reused(void) { return g_close_reused; }

EMSCRIPTEN_KEEPALIVE
int probe_poll_close_revents(void) { return g_close_revents; }

EMSCRIPTEN_KEEPALIVE
int probe_poll_close_read(void) { return g_close_read; }

EMSCRIPTEN_KEEPALIVE
int probe_poll_dup2_reused(void) { return g_dup2_reused; }

EMSCRIPTEN_KEEPALIVE
int probe_poll_dup2_revents(void) { return g_dup2_revents; }

EMSCRIPTEN_KEEPALIVE
int probe_poll_dup2_read(void) { return g_dup2_read; }

/* Write one byte through a writer fd, close it, and return a reader fd at
 * offset 0. The writer close is the peer going away. */
static int probe_seed_file(const char* path, char byte) {
  int writer = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
  if (writer < 0)
    return -1;
  if (write(writer, &byte, 1) != 1) {
    close(writer);
    return -1;
  }
  close(writer);
  return open(path, O_RDONLY);
}

/* Returns 0 when the data read ends at EOF on the following check. */
EMSCRIPTEN_KEEPALIVE
int probe_poll_eof_round(void) {
  g_eof_revents = 0;
  g_eof_read = -1;

  int read_fd = probe_seed_file(PROBE_EOF_PATH, 'e');
  if (read_fd < 0)
    return -1;

  struct pollfd entry = {read_fd, POLLIN, 0};
  if (poll(&entry, 1, 0) != 1 || !(entry.revents & POLLIN)) {
    close(read_fd);
    return -2;
  }

  char buffer[8];
  ssize_t got = read(read_fd, buffer, sizeof(buffer));
  if (got != 1 || buffer[0] != 'e') {
    close(read_fd);
    return -3;
  }

  entry.revents = 0;
  int ready = poll(&entry, 1, 0);
  ssize_t at_eof = read(read_fd, buffer, sizeof(buffer));
  close(read_fd);

  g_eof_revents = entry.revents;
  g_eof_read = (int)at_eof;
  int hup = (entry.revents & (POLLIN | POLLHUP)) == (POLLIN | POLLHUP);
  return ready == 1 && hup && at_eof == 0 ? 0 : -4;
}

/* Returns 0 when a closed descriptor's pending byte does not follow the
 * number into the next open. */
EMSCRIPTEN_KEEPALIVE
int probe_poll_close_round(void) {
  g_close_reused = 0;
  g_close_revents = 0;
  g_close_read = -1;

  int read_fd = probe_seed_file(PROBE_CLOSE_PATH, 'c');
  if (read_fd < 0)
    return -1;

  struct pollfd entry = {read_fd, POLLIN, 0};
  if (poll(&entry, 1, 0) != 1 || !(entry.revents & POLLIN)) {
    close(read_fd);
    return -2;
  }

  /* Leave the probed byte pending and drop the descriptor. */
  close(read_fd);

  int fresh = open(PROBE_CLOSE_PATH, O_RDONLY);
  if (fresh < 0)
    return -3;
  g_close_reused = fresh == read_fd ? 1 : 0;
  if (!g_close_reused) {
    close(fresh);
    return -4;
  }

  /* Position at the end of the one byte file. The first check has to
   * report EOF and the first read has to return 0. */
  if (lseek(fresh, 1, SEEK_SET) != 1) {
    close(fresh);
    return -5;
  }
  entry.fd = fresh;
  entry.events = POLLIN;
  entry.revents = 0;
  int ready = poll(&entry, 1, 0);
  char buffer[8];
  ssize_t got = read(fresh, buffer, sizeof(buffer));
  close(fresh);

  g_close_revents = entry.revents;
  g_close_read = (int)got;
  int hup = (entry.revents & (POLLIN | POLLHUP)) == (POLLIN | POLLHUP);
  return ready == 1 && hup && got == 0 ? 0 : -6;
}

/* dup2 replaces the destination descriptor without calling close(), so
 * the close hook never runs for it. A probed byte pending on that number
 * belongs to the dead stream and has to go with it. The source is the same
 * file at end of file, so the first check has to report EOF and the first
 * read 0. A stale slot shows as POLLIN alone and the old byte returned. */
EMSCRIPTEN_KEEPALIVE
int probe_poll_dup2_round(void) {
  g_dup2_reused = 0;
  g_dup2_revents = 0;
  g_dup2_read = -1;

  int read_fd = probe_seed_file(PROBE_DUP2_PATH, 'c');
  if (read_fd < 0)
    return -1;

  struct pollfd entry = {read_fd, POLLIN, 0};
  if (poll(&entry, 1, 0) != 1 || !(entry.revents & POLLIN)) {
    close(read_fd);
    return -2;
  }

  int source = open(PROBE_DUP2_PATH, O_RDONLY);
  if (source < 0) {
    close(read_fd);
    return -3;
  }
  if (lseek(source, 1, SEEK_SET) != 1) {
    close(source);
    close(read_fd);
    return -4;
  }

  int replaced = dup2(source, read_fd);
  close(source);
  g_dup2_reused = replaced == read_fd ? 1 : 0;
  if (!g_dup2_reused) {
    close(read_fd);
    return -5;
  }

  entry.revents = 0;
  int ready = poll(&entry, 1, 0);
  char buffer[8];
  ssize_t got = read(read_fd, buffer, sizeof(buffer));
  close(read_fd);

  g_dup2_revents = entry.revents;
  g_dup2_read = (int)got;
  int hup = (entry.revents & (POLLIN | POLLHUP)) == (POLLIN | POLLHUP);
  return ready == 1 && hup && got == 0 ? 0 : -6;
}
