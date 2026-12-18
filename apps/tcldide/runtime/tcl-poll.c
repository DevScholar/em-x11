/*
 * tcl-poll.c — minimal poll/select override for the Tcl-only runtime.
 *
 * This file keeps the fd-readiness part that a Tcl client needs and drops
 * every em-x11 Display dependency: no Display-fd registry, no pushback
 * buffer, no signal delivery. The split is about what the Tcl-only build
 * links, not about a second yield policy. The wait itself goes through
 * wait_core.c, which owns the interval table, the idle backoff and the
 * wake slot, so this file no longer carries a sleep loop.
 *
 * Tcl's default Unix notifier (tclUnixNotfy.c) calls select() to wait for
 * events. Emscripten's libc select() is non-blocking — without an override
 * the notifier busy-loops. poll() probes once, then suspends in the wait
 * core, which yields to the browser and resumes when an fd is ready or a
 * producer calls em_x11_wait_wake().
 */

#include "wait_core.h"

#include <emscripten.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stddef.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

/* ---- pushback buffer for the readiness fallback ------------------------
 *
 * FIONREAD answers "how many bytes are queued" without touching them, and it
 * works for regular files and sockets. It does not work for an Emscripten
 * pipe: libpipefs answers the ioctl with EINVAL, so every pipe fd takes the
 * fallback. The fallback has to consume a byte to learn whether the fd is
 * readable, and that byte used to be dropped. poll() is an observer on Linux
 * and Tcl reads the channel right after select() returns, so a dropped byte
 * is the first byte of every Tcl channel read.
 *
 * The probe keeps the byte here and __wrap_read serves it before the real
 * read, so the reader sees the stream it would have seen without the probe.
 * One byte per fd is enough because a second probe never runs while a byte
 * is pending: fd_is_readable reports readable as soon as the slot is filled,
 * and the caller reads the channel before it waits again.
 *
 * -Wl,--wrap=read on the final link line activates this. Without the flag
 * __wrap_read is never called and the byte is dropped, so the unit refuses
 * to compile unless the build either sets TCL_POLL_HAVE_READ_WRAP or states
 * TCL_POLL_ALLOW_LOSSY_PROBE that it accepts the loss. Under the wrap the
 * probe reads through __real_read, so the byte it takes is always the next
 * unread one and the slot is written at most once.
 *
 * The slot is keyed by fd number, so a descriptor that goes away while a
 * probed byte is still pending would leave that byte attached to the next
 * descriptor that lands on the same number. __wrap_close drops the slot
 * before the descriptor is released, which keeps a reused number starting
 * empty. __wrap_dup2 does the same for the destination number, because
 * dup2 closes that descriptor without a separate close call.
 *
 * -Wl,--wrap=close activates the close hook, together with
 * TCL_POLL_HAVE_CLOSE_WRAP. Without it a reused number inherits the stale
 * byte and the first read after the peer closed returns that byte instead
 * of EOF.
 *
 * A build that cannot carry the read wrap states TCL_POLL_ALLOW_LOSSY_PROBE
 * instead. The fallback then leaves the slot alone, because nothing would
 * drain it, and records every dropped byte with the probe time, so the loss
 * is a property of the build that a host can log rather than missing
 * channel input found later. */

#define TCL_POLL_PEEKBUF_SIZE FD_SETSIZE

#if !defined(TCL_POLL_HAVE_READ_WRAP) && !defined(TCL_POLL_ALLOW_LOSSY_PROBE)
#error "tcl-poll.c drops a probed byte without TCL_POLL_HAVE_READ_WRAP; define TCL_POLL_ALLOW_LOSSY_PROBE to accept the loss"
#endif

static unsigned char g_tcl_poll_peek_byte[TCL_POLL_PEEKBUF_SIZE];
static unsigned char g_tcl_poll_peek_valid[TCL_POLL_PEEKBUF_SIZE];

#ifdef TCL_POLL_ALLOW_LOSSY_PROBE
static unsigned long g_tcl_poll_loss_bytes;
static double g_tcl_poll_loss_micros;
static double g_tcl_poll_loss_max_micros;

static void tcl_poll_note_loss(double started_ms) {
  double micros = (em_x11_wait_now_ms() - started_ms) * 1000.0;
  if (micros < 0.0)
    micros = 0.0;
  g_tcl_poll_loss_bytes++;
  g_tcl_poll_loss_micros += micros;
  if (micros > g_tcl_poll_loss_max_micros)
    g_tcl_poll_loss_max_micros = micros;
}

EMSCRIPTEN_KEEPALIVE
unsigned int tcl_poll_loss_bytes(void) {
  return (unsigned int)g_tcl_poll_loss_bytes;
}

EMSCRIPTEN_KEEPALIVE
double tcl_poll_loss_micros(void) { return g_tcl_poll_loss_micros; }

EMSCRIPTEN_KEEPALIVE
double tcl_poll_loss_max_micros(void) { return g_tcl_poll_loss_max_micros; }

/* A host that logs the counters per request starts each request from zero
 * instead of subtracting an earlier sample, which underflows when the
 * counter wraps and drifts when two readers sample at different times. */
EMSCRIPTEN_KEEPALIVE
void tcl_poll_loss_reset(void) {
  g_tcl_poll_loss_bytes = 0;
  g_tcl_poll_loss_micros = 0.0;
  g_tcl_poll_loss_max_micros = 0.0;
}
#endif

#ifdef TCL_POLL_HAVE_READ_WRAP
extern ssize_t __real_read(int fd, void* buffer, size_t count);
#endif

#ifdef TCL_POLL_HAVE_CLOSE_WRAP
extern int __real_close(int fd);
#endif

#ifdef TCL_POLL_HAVE_DUP2_WRAP
extern int __real_dup2(int old_fd, int new_fd);
#endif

/* One byte for the readiness probe, bypassing the pushback when the wrap is
 * active. */
static ssize_t tcl_poll_probe_read(int fd, char* byte) {
#ifdef TCL_POLL_HAVE_READ_WRAP
  return __real_read(fd, byte, 1);
#else
  return read(fd, byte, 1);
#endif
}

/* ---- fd readiness helpers --------------------------------------------- */

/* Return values:
 *   >0  — ready (1 = data, 2 = EOF / peer closed)
 *    0  — not ready, no error
 *   -1  — EBADF (fd invalid) → POLLNVAL
 *   -2  — real I/O error → POLLERR */

static int fd_is_readable(int fd) {
  int flags = fcntl(fd, F_GETFL, 0);
  if (flags == -1)
    return -1; /* EBADF → POLLNVAL */

  /* A byte taken by an earlier probe is still unread, so the fd is readable
   * no matter what the platform says about the queue. */
  if (fd >= 0 && fd < TCL_POLL_PEEKBUF_SIZE && g_tcl_poll_peek_valid[fd])
    return 1;

  /* Non-destructive check: how many bytes are waiting? */
  int nbytes = 0;
  if (ioctl(fd, FIONREAD, &nbytes) == 0)
    return nbytes > 0 ? 1 : 0;

  /* FIONREAD failed, so the only way to answer is a non-blocking read of
   * one byte. Keep it for the reader instead of dropping it. A build that
   * accepts the loss records the drop and the probe time instead. */
  int saved_flags = flags;
  if (!(flags & O_NONBLOCK))
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

#ifdef TCL_POLL_ALLOW_LOSSY_PROBE
  double started_ms = em_x11_wait_now_ms();
#endif
  char c;
  ssize_t n = tcl_poll_probe_read(fd, &c);

  if (!(saved_flags & O_NONBLOCK))
    fcntl(fd, F_SETFL, saved_flags);

  if (n > 0) {
#ifdef TCL_POLL_ALLOW_LOSSY_PROBE
    tcl_poll_note_loss(started_ms);
#else
    if (fd >= 0 && fd < TCL_POLL_PEEKBUF_SIZE) {
      g_tcl_poll_peek_byte[fd] = (unsigned char)c;
      g_tcl_poll_peek_valid[fd] = 1;
    }
#endif
    return 1;
  }
  if (n == 0) return 2; /* EOF → POLLIN | POLLHUP */
  if (errno == EAGAIN || errno == EWOULDBLOCK)
    return 0;
  return -2; /* real error → POLLERR */
}

static int fd_is_writable(int fd) {
  int flags = fcntl(fd, F_GETFL, 0);
  if (flags == -1)
    return -1;
  int accmode = flags & O_ACCMODE;
  return (accmode == O_WRONLY || accmode == O_RDWR) ? 1 : 0;
}

/* ---- non-blocking poll ------------------------------------------------ */

static int poll_check(struct pollfd* fds, nfds_t nfds) {
  int ready = 0;

  for (nfds_t i = 0; i < nfds; i++) {
    fds[i].revents = 0;

    if (fds[i].fd < 0)
      continue;

    /* POLLIN / POLLPRI */
    if (fds[i].events & (POLLIN | POLLPRI)) {
      int readable = fd_is_readable(fds[i].fd);

      if (readable == 1) {
        if (fds[i].events & POLLIN)
          fds[i].revents |= POLLIN;
        if (fds[i].events & POLLPRI)
          fds[i].revents |= POLLPRI;
        ready++;
      } else if (readable == 2) {
        if (fds[i].events & POLLIN)
          fds[i].revents |= (POLLIN | POLLHUP);
        if (fds[i].events & POLLPRI)
          fds[i].revents |= POLLPRI;
        ready++;
      } else if (readable == -1) {
        fds[i].revents |= POLLNVAL;
        ready++;
        continue;
      } else if (readable == -2) {
        fds[i].revents |= POLLERR;
        ready++;
      }
    }

    /* POLLOUT */
    if (fds[i].events & POLLOUT) {
      int writable = fd_is_writable(fds[i].fd);
      if (writable > 0) {
        fds[i].revents |= POLLOUT;
        ready++;
      } else if (writable == -1) {
        fds[i].revents |= POLLNVAL;
        ready++;
      }
    }
  }

  return ready;
}

/* ---- poll() ----------------------------------------------------------- */

typedef struct {
  struct pollfd* fds;
  nfds_t nfds;
  int ready; /* result of the last probe, kept for the READY return */
} TclPollWaitContext;

/* Non-consuming readiness probe where the platform allows it. poll_check
 * rewrites revents on every call, so the last result is kept: the ready
 * check after the wait must not run poll_check again, or a readiness
 * check that had to consume a byte would see an empty fd the second
 * time. */
static int tcl_poll_wait_probe(void* context) {
  TclPollWaitContext* wait = context;
  wait->ready = poll_check(wait->fds, wait->nfds);
  return wait->ready > 0;
}

int poll(struct pollfd* fds, nfds_t nfds, int timeout) {
  if (nfds > FD_SETSIZE) {
    errno = EINVAL;
    return -1;
  }
  if (nfds > 0 && !fds) {
    errno = EFAULT;
    return -1;
  }

  int ready = poll_check(fds, nfds);
  if (ready > 0 || timeout == 0)
    return ready;

  TclPollWaitContext wait = {fds, nfds, 0};
  EmX11WaitSpec spec = {
    .probe = tcl_poll_wait_probe,
    .context = &wait,
    .timeout_ms = timeout,
  };
  EmX11WaitStatus status = em_x11_wait(&spec);

  if (status == EM_X11_WAIT_READY)
    return wait.ready;
  if (status == EM_X11_WAIT_TIMEOUT)
    return 0;

  /* SUSPEND means the build has no synchronous backend; REFUSED means the
   * loop stack is full. Both surface as EINTR, the retryable poll error,
   * instead of spinning in wasm. */
  errno = EINTR;
  return -1;
}

/* ---- select() --------------------------------------------------------- */

int select(int nfds,
           fd_set* readfds,
           fd_set* writefds,
           fd_set* exceptfds,
           struct timeval* timeout) {
  if (nfds < 0 || nfds > FD_SETSIZE) {
    errno = EINVAL;
    return -1;
  }

  struct pollfd pfds[FD_SETSIZE];
  nfds_t pidx = 0;

  for (int fd = 0; fd < nfds && pidx < FD_SETSIZE; fd++) {
    short events = 0;
    if (readfds   && FD_ISSET(fd, readfds))   events |= POLLIN;
    if (writefds  && FD_ISSET(fd, writefds))  events |= POLLOUT;
    if (exceptfds && FD_ISSET(fd, exceptfds)) events |= POLLPRI;
    if (events) {
      pfds[pidx].fd = fd;
      pfds[pidx].events = events;
      pfds[pidx].revents = 0;
      pidx++;
    }
  }

  if (readfds)   FD_ZERO(readfds);
  if (writefds)  FD_ZERO(writefds);
  if (exceptfds) FD_ZERO(exceptfds);

  int poll_timeout;
  if (!timeout) {
    poll_timeout = -1;
  } else if (timeout->tv_sec == 0 && timeout->tv_usec == 0) {
    poll_timeout = 0;
  } else {
    poll_timeout = timeout->tv_sec * 1000 + timeout->tv_usec / 1000;
    if (poll_timeout == 0)
      poll_timeout = 1;
  }

  int ret = poll(pfds, pidx, poll_timeout);
  if (ret <= 0)
    return ret;

  int count = 0;
  for (nfds_t i = 0; i < pidx; i++) {
    short rev = pfds[i].revents;
    if (rev & (POLLIN | POLLHUP | POLLERR)) {
      if (readfds) {
        FD_SET(pfds[i].fd, readfds);
        count++;
      }
    }
    if (rev & POLLOUT) {
      if (writefds) {
        FD_SET(pfds[i].fd, writefds);
        count++;
      }
    }
    if (rev & POLLPRI) {
      if (exceptfds) {
        FD_SET(pfds[i].fd, exceptfds);
        count++;
      }
    }
  }
  return count;
}

/* ---- __wrap_read: hand a probed byte back to the real reader ----------
 *
 * When the fallback read one byte to answer a readiness check, this serves
 * it before the rest of the stream, so the caller sees every byte in the
 * order the writer produced it. Chaining to __real_read keeps a large read
 * a single call from the caller's point of view.
 *
 * Link with -Wl,--wrap=read to activate. Without the wrap this unit is
 * never called and the probed byte is dropped, which is why the CMake
 * target sets TCL_POLL_HAVE_READ_WRAP together with the flag. */

#ifdef TCL_POLL_HAVE_READ_WRAP

ssize_t __wrap_read(int fd, void* buffer, size_t count) {
  if (fd >= 0 && fd < TCL_POLL_PEEKBUF_SIZE && count > 0 &&
      g_tcl_poll_peek_valid[fd]) {
    *(char*)buffer = (char)g_tcl_poll_peek_byte[fd];
    g_tcl_poll_peek_valid[fd] = 0;
    if (count > 1) {
      ssize_t tail = __real_read(fd, (char*)buffer + 1, count - 1);
      return tail >= 0 ? 1 + tail : 1;
    }
    return 1;
  }
  return __real_read(fd, buffer, count);
}

#endif

/* ---- __wrap_close: drop a pending pushback byte ------------------------
 *
 * The pushback slot is indexed by fd number. A descriptor closed with a
 * probed byte still pending would hand that byte to whichever pipe is
 * opened next under the same number, and the reader would take a byte from
 * the dead stream before it could see EOF. Clearing the slot first makes a
 * reused number start clean, so a closed peer is reported by the first
 * read instead of after a phantom round.
 *
 * Link with -Wl,--wrap=close to activate. */

#ifdef TCL_POLL_HAVE_CLOSE_WRAP

int __wrap_close(int fd) {
  if (fd >= 0 && fd < TCL_POLL_PEEKBUF_SIZE)
    g_tcl_poll_peek_valid[fd] = 0;
  return __real_close(fd);
}

#endif

/* ---- __wrap_dup2: drop the byte the destination number replaces --------
 *
 * dup2(old_fd, new_fd) closes the descriptor that new_fd referred to
 * without a separate close call, so the close hook never sees it. The slot
 * is keyed by fd number, and the dead descriptor's byte would stay attached
 * to new_fd, where the next reader would take it before it could see the
 * new stream's data or EOF. The source slot stays, because it still belongs
 * to old_fd and copying it would deliver the byte on both numbers.
 *
 * Link with -Wl,--wrap=dup2 to activate. */

#ifdef TCL_POLL_HAVE_DUP2_WRAP

int __wrap_dup2(int old_fd, int new_fd) {
  int result = __real_dup2(old_fd, new_fd);
  if (result >= 0 && new_fd != old_fd && new_fd >= 0 &&
      new_fd < TCL_POLL_PEEKBUF_SIZE)
    g_tcl_poll_peek_valid[new_fd] = 0;
  return result;
}

#endif
