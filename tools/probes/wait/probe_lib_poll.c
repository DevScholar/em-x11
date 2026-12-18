/*
 * poll() probe for the library copy at native/em_x11/poll.c.
 *
 * tcl-poll.c has its own suite that covers the Tcl-only runtime. The
 * library copy is linked by every demo and both app runtimes, so the same
 * pushback contract is checked here against that file directly.
 *
 * An Emscripten pipe answers FIONREAD with EINVAL and a MEMFS file answers
 * it with ENOTTY, so both take the fallback that reads one byte to learn
 * whether the fd is readable. The probe keeps that byte in a slot keyed by
 * fd number and serves it from __wrap_read. Two cases follow from the key:
 *
 *   - A stashed byte makes the fd readable on the next check even when the
 *     queue reports empty, because the byte is no longer in the queue.
 *   - Closing the fd has to drop the slot and the Display registry entry,
 *     or the next descriptor that lands on the same number inherits them.
 *
 * Built into probe-libpoll only. Not part of the library.
 */

#include "em_x11_internal.h"

#include <emscripten.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <string.h>
#include <unistd.h>

/* poll.c calls this at every cooperative yield point. The probe has no
 * signal source, so the body stays empty. */
void em_x11_deliver_pending_signals(void) {}

#define LIB_POLL_TEXT "abcdef"
#define LIB_POLL_TEXT_LEN 6

#define LIB_POLL_KEEP_PATH "/tmp/lib-poll-keep"
#define LIB_POLL_EOF_PATH "/tmp/lib-poll-eof"
#define LIB_POLL_CLOSE_PATH "/tmp/lib-poll-close"
#define LIB_POLL_DISPLAY_PATH "/tmp/lib-poll-display"
#define LIB_POLL_DUP2_PATH "/tmp/lib-poll-dup2"
#define LIB_POLL_LOSSY_PATH "/tmp/lib-poll-lossy"

static int g_lib_eof_revents;
static int g_lib_eof_read;
static int g_lib_close_reused;
static int g_lib_close_revents;
static int g_lib_close_read;
static int g_lib_display_reused;
static int g_lib_display_revents;
static int g_lib_display_read;
static int g_lib_dup2_reused;
static int g_lib_dup2_revents;
static int g_lib_dup2_read;

EMSCRIPTEN_KEEPALIVE
int probe_lib_poll_eof_revents(void) { return g_lib_eof_revents; }

EMSCRIPTEN_KEEPALIVE
int probe_lib_poll_eof_read(void) { return g_lib_eof_read; }

EMSCRIPTEN_KEEPALIVE
int probe_lib_poll_close_reused(void) { return g_lib_close_reused; }

EMSCRIPTEN_KEEPALIVE
int probe_lib_poll_close_revents(void) { return g_lib_close_revents; }

EMSCRIPTEN_KEEPALIVE
int probe_lib_poll_close_read(void) { return g_lib_close_read; }

EMSCRIPTEN_KEEPALIVE
int probe_lib_poll_display_reused(void) { return g_lib_display_reused; }

EMSCRIPTEN_KEEPALIVE
int probe_lib_poll_display_revents(void) { return g_lib_display_revents; }

EMSCRIPTEN_KEEPALIVE
int probe_lib_poll_display_read(void) { return g_lib_display_read; }

EMSCRIPTEN_KEEPALIVE
int probe_lib_poll_dup2_reused(void) { return g_lib_dup2_reused; }

EMSCRIPTEN_KEEPALIVE
int probe_lib_poll_dup2_revents(void) { return g_lib_dup2_revents; }

EMSCRIPTEN_KEEPALIVE
int probe_lib_poll_dup2_read(void) { return g_lib_dup2_read; }

/* Write the pattern, close the writer, and hand back a reader at offset 0. */
static int lib_poll_seed_file(const char* path, const char* text, int length) {
  int writer = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
  if (writer < 0)
    return -1;
  if (write(writer, text, (size_t)length) != length) {
    close(writer);
    return -1;
  }
  close(writer);
  return open(path, O_RDONLY);
}

static int lib_poll_read_all(int fd) {
  char buffer[64];
  int total = 0;
  while (total < (int)sizeof(buffer)) {
    ssize_t got = read(fd, buffer + total, sizeof(buffer) - (size_t)total);
    if (got <= 0)
      break;
    total += (int)got;
  }
  if (total != LIB_POLL_TEXT_LEN)
    return -total;
  for (int index = 0; index < total; index++) {
    if (buffer[index] != LIB_POLL_TEXT[index])
      return -total;
  }
  return total;
}

/* Repeat the probe before reading, the way a notifier can. The reader must
 * still receive the whole pattern and in order. */
EMSCRIPTEN_KEEPALIVE
int probe_lib_poll_keep_round(int repeats) {
  int fd =
    lib_poll_seed_file(LIB_POLL_KEEP_PATH, LIB_POLL_TEXT, LIB_POLL_TEXT_LEN);
  if (fd < 0)
    return -1;

  struct pollfd entry = {fd, POLLIN, 0};
  for (int pass = 0; pass < repeats; pass++) {
    entry.revents = 0;
    if (poll(&entry, 1, 0) != 1 || !(entry.revents & POLLIN)) {
      close(fd);
      return -2;
    }
  }

  int total = lib_poll_read_all(fd);
  close(fd);
  return total;
}

/* The writer closed while the probe holds the only byte. The reader takes
 * that byte, and the next check reports EOF without another data round. */
EMSCRIPTEN_KEEPALIVE
int probe_lib_poll_eof_round(void) {
  g_lib_eof_revents = 0;
  g_lib_eof_read = -1;

  int fd = lib_poll_seed_file(LIB_POLL_EOF_PATH, "e", 1);
  if (fd < 0)
    return -1;

  struct pollfd entry = {fd, POLLIN, 0};
  if (poll(&entry, 1, 0) != 1 || !(entry.revents & POLLIN)) {
    close(fd);
    return -2;
  }

  char buffer[8];
  ssize_t got = read(fd, buffer, sizeof(buffer));
  if (got != 1 || buffer[0] != 'e') {
    close(fd);
    return -3;
  }

  entry.revents = 0;
  int ready = poll(&entry, 1, 0);
  ssize_t at_eof = read(fd, buffer, sizeof(buffer));
  close(fd);

  g_lib_eof_revents = entry.revents;
  g_lib_eof_read = (int)at_eof;
  int hup = (entry.revents & (POLLIN | POLLHUP)) == (POLLIN | POLLHUP);
  return ready == 1 && hup && at_eof == 0 ? 0 : -4;
}

/* Close the descriptor with a probed byte pending, then reuse the number.
 * The new reader starts at end of file, so the first check has to report
 * EOF and the first read has to return 0. */
EMSCRIPTEN_KEEPALIVE
int probe_lib_poll_close_round(void) {
  g_lib_close_reused = 0;
  g_lib_close_revents = 0;
  g_lib_close_read = -1;

  int fd = lib_poll_seed_file(LIB_POLL_CLOSE_PATH, "c", 1);
  if (fd < 0)
    return -1;

  struct pollfd entry = {fd, POLLIN, 0};
  if (poll(&entry, 1, 0) != 1 || !(entry.revents & POLLIN)) {
    close(fd);
    return -2;
  }

  /* The probe holds the byte; drop the descriptor without reading it. */
  close(fd);

  int fresh = open(LIB_POLL_CLOSE_PATH, O_RDONLY);
  if (fresh < 0)
    return -3;
  g_lib_close_reused = fresh == fd ? 1 : 0;
  if (!g_lib_close_reused) {
    close(fresh);
    return -4;
  }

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

  g_lib_close_revents = entry.revents;
  g_lib_close_read = (int)got;
  int hup = (entry.revents & (POLLIN | POLLHUP)) == (POLLIN | POLLHUP);
  return ready == 1 && hup && got == 0 ? 0 : -6;
}

/* A Display fd entry is keyed by fd number too. A closed number that
 * carries a stale entry would make poll() read the dead Display's ring
 * buffer and report nothing for an unrelated file. */
EMSCRIPTEN_KEEPALIVE
int probe_lib_poll_display_round(void) {
  g_lib_display_reused = 0;
  g_lib_display_revents = 0;
  g_lib_display_read = -1;

  static Display fake_display;
  memset(&fake_display, 0, sizeof(fake_display));
  fake_display.event_head = 0;
  fake_display.event_tail = 0;

  int fd = lib_poll_seed_file(LIB_POLL_DISPLAY_PATH, "d", 1);
  if (fd < 0)
    return -1;

  em_x11_poll_register_display_fd(fd, &fake_display);
  close(fd);

  int fresh = open(LIB_POLL_DISPLAY_PATH, O_RDONLY);
  if (fresh < 0)
    return -2;
  g_lib_display_reused = fresh == fd ? 1 : 0;
  if (!g_lib_display_reused) {
    close(fresh);
    return -3;
  }

  if (lseek(fresh, 1, SEEK_SET) != 1) {
    close(fresh);
    return -4;
  }

  struct pollfd entry = {fresh, POLLIN, 0};
  int ready = poll(&entry, 1, 0);
  char buffer[8];
  ssize_t got = read(fresh, buffer, sizeof(buffer));
  close(fresh);

  g_lib_display_revents = entry.revents;
  g_lib_display_read = (int)got;
  int hup = (entry.revents & (POLLIN | POLLHUP)) == (POLLIN | POLLHUP);
  return ready == 1 && hup && got == 0 ? 0 : -5;
}

/* dup2 replaces the descriptor at its destination without calling close().
 * The destination number carries a probed byte that belongs to the dead
 * stream, so the dup2 hook has to drop it. The source is the same file
 * positioned at its end, so the first check has to report EOF and the
 * first read has to return 0. A stale slot would make the check report
 * only POLLIN and the read return the replaced stream's byte. */
EMSCRIPTEN_KEEPALIVE
int probe_lib_poll_dup2_round(void) {
  g_lib_dup2_reused = 0;
  g_lib_dup2_revents = 0;
  g_lib_dup2_read = -1;

  int fd = lib_poll_seed_file(LIB_POLL_DUP2_PATH, "c", 1);
  if (fd < 0)
    return -1;

  struct pollfd entry = {fd, POLLIN, 0};
  if (poll(&entry, 1, 0) != 1 || !(entry.revents & POLLIN)) {
    close(fd);
    return -2;
  }

  int source = open(LIB_POLL_DUP2_PATH, O_RDONLY);
  if (source < 0) {
    close(fd);
    return -3;
  }
  if (lseek(source, 1, SEEK_SET) != 1) {
    close(source);
    close(fd);
    return -4;
  }

  int replaced = dup2(source, fd);
  close(source);
  g_lib_dup2_reused = replaced == fd ? 1 : 0;
  if (!g_lib_dup2_reused) {
    close(fd);
    return -5;
  }

  entry.revents = 0;
  int ready = poll(&entry, 1, 0);
  char buffer[8];
  ssize_t got = read(fd, buffer, sizeof(buffer));
  close(fd);

  g_lib_dup2_revents = entry.revents;
  g_lib_dup2_read = (int)got;
  int hup = (entry.revents & (POLLIN | POLLHUP)) == (POLLIN | POLLHUP);
  return ready == 1 && hup && got == 0 ? 0 : -6;
}

/* ---- the link without the read wrapper ---------------------------------
 *
 * A side module cannot pass -Wl,--wrap=read, so the fallback cannot hand
 * the probed byte back. The unit states EM_X11_POLL_ALLOW_BYTE_LOSS and
 * drops the byte on purpose, counting it and the probe time. Each pass
 * writes the six-byte pattern, probes readiness once, then reads what is
 * left. Five bytes must arrive in order, and the caller checks the drop
 * counters moved by one per pass. */

#ifdef EM_X11_POLL_ALLOW_BYTE_LOSS

EMSCRIPTEN_KEEPALIVE
int probe_lib_poll_lossy_round(int repeats) {
  int completed = 0;

  for (int pass = 0; pass < repeats; pass++) {
    int fd =
      lib_poll_seed_file(LIB_POLL_LOSSY_PATH, LIB_POLL_TEXT, LIB_POLL_TEXT_LEN);
    if (fd < 0)
      return -1;

    struct pollfd entry = {fd, POLLIN, 0};
    if (poll(&entry, 1, 0) != 1 || !(entry.revents & POLLIN)) {
      close(fd);
      return -2;
    }

    char buffer[64];
    int total = 0;
    while (total < (int)sizeof(buffer)) {
      ssize_t got = read(fd, buffer + total, sizeof(buffer) - (size_t)total);
      if (got <= 0)
        break;
      total += (int)got;
    }
    close(fd);

    if (total != LIB_POLL_TEXT_LEN - 1)
      return -3;
    for (int index = 0; index < total; index++) {
      if (buffer[index] != LIB_POLL_TEXT[index + 1])
        return -4;
    }
    completed++;
  }

  return completed;
}

#endif
