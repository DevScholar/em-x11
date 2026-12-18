/*
 * Strong-symbol overrides for poll(), select(), ppoll(), pselect().
 *
 * Emscripten's libc poll/select lower to __syscall_poll which does a
 * non-blocking fd-readiness check.  For the blocking case (timeout > 0
 * or NULL), the browser has no kernel to put the thread to sleep on —
 * the JS event loop is the master.  We replace poll/select with versions
 * that yield to the browser via emscripten_sleep() under JSPI,
 * suspending the wasm call so DOM/X11 events arrive freely.
 *
 * == Linux compatibility ==
 *
 * poll() is a PURE OBSERVER on Linux — it never consumes fd data.  We
 * preserve this by:
 *
 *   - Display fds (self-pipe read ends): checking the em_x11 ring buffer
 *     directly (dpy->event_head != dpy->event_tail), never reading the
 *     pipe.  The pipe bytes are wakeup signals; the ring buffer is the
 *     authoritative data store.
 *
 *   - Other fds: trying FIONREAD ioctl first (non-destructive, works
 *     for Emscripten pipes and sockets).  When FIONREAD is unavailable
 *     the fallback consumes 1 byte via a non-blocking read — that byte
 *     is stashed in a per-fd pushback buffer and returned to the real
 *     reader via __wrap_read() (see bottom of file), preserving the
 *     Linux poll() observer contract.  A stashed byte also answers the
 *     next readiness check on its own, because the queue it came from
 *     can report empty while the byte is still unread.
 *
 *   - __wrap_close() drops the pushback byte and the Display fd entry
 *     before the descriptor is released, so a reused fd number starts
 *     clean and a closed peer reaches EOF on the first read.
 *
 *   - __wrap_dup2() drops the same state for the destination number,
 *     because dup2 silently closes the descriptor that held it.
 *
 *   - A link without --wrap=read cannot hand the probed byte back. Such
 *     a build states -DEM_X11_POLL_ALLOW_BYTE_LOSS and the fallback then
 *     drops the byte on purpose, counting it and the probe time. A side
 *     module is the build shape that needs this, because wasm-ld cannot
 *     wrap a symbol it imports.
 *
 *   - POLLNVAL is set when fcntl(F_GETFL) returns -1 (EBADF).
 *   - POLLHUP is set when a non-blocking read returns EOF (peer closed).
 *   - POLLERR is set on real I/O errors from the probe read.
 *
 *   - ppoll() and pselect() accept the sigmask parameter for API
 *     compatibility; the mask is ignored by default.  Signal delivery
 *     is handled cooperatively via em_x11_deliver_pending_signals().
 *
 *   - Input validation sets errno (EFAULT, EINVAL) matching Linux.
 *
 * == Blocking architecture ==
 *
 * The blocking path is a single call into wait_core.c, which owns the
 * interval policy, the loop-ownership stack, and the JSPI suspension.
 * Each suspension yields to the browser event loop, DOM/X11 events
 * arrive, the ring buffer fills, the self-pipe receives wakeup bytes.
 * When the sleep expires the stack rewinds, all fds are re-probed, and
 * poll() returns as soon as any is ready.
 *
 * Signal handlers fire at cooperative points through the wait core's
 * after_yield hook, so SIGALRM / SIGCHLD / SIGINT are delivered while
 * the caller is blocked here.
 *
 * A build without JSPI cannot suspend from C. poll() then reports the
 * missing backend once and returns -1/EINTR so the caller retries from
 * JS instead of spinning in wasm. See wait_core.h.
 *
 * This follows the same strong-symbol pattern as process.c (execvp).
 *
 *   em_x11_event_queue_push → write(wakeup_fd) → pipe becomes readable
 *                            → poll/select returns → file handler runs
 *                            → XEventsQueued drains pipe → processes events
 */

#include "em_x11_internal.h"
#include "wait_core.h"

#include <emscripten.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

/* ---- pushback buffer for poll() destructive fallback ---------------------
 *
 * When FIONREAD ioctl is unsupported on a non-Display fd, poll() falls
 * back to a 1-byte non-blocking read() to determine readiness.  That
 * consumes data the real reader (e.g. a file-handler callback) would
 * expect to see, violating the Linux poll() contract that poll is a
 * PURE OBSERVER.
 *
 * We stash the consumed byte here and serve it from __wrap_read() (see
 * bottom of file) so the next read(fd) on that fd returns the byte
 * first, then falls through to the real read.  Capacity is 1 byte per
 * fd — multiple poll() passes between reads lose data, same as on Linux
 * where multiple threads racing on the same fd without synchronisation
 * produce undefined results.
 *
 * -Wl,--wrap=read is required on the final link line for the pushback
 * to work.  Without it, __wrap_read is dead code and the consumed byte
 * is silently lost (the pre-existing limitation).  Consumers that only
 * use Display fds (which go through the non-destructive ring-buffer
 * path) don't need the wrap.
 *
 * A build that cannot carry the wrap, which in this tree means a side
 * module, has to say so at compile time with
 * -DEM_X11_POLL_ALLOW_BYTE_LOSS.  The fallback then leaves the pushback
 * slot alone, because nothing would ever drain it, and records every
 * dropped byte together with the time the probe spent.  The loss is a
 * known property of the build instead of missing input found later, and
 * the counters below make it visible to the host.  A side module that
 * omits the definition does not compile.
 *
 * The slot is keyed by fd number, so a descriptor that is closed with a
 * probed byte still pending would hand that byte to the next descriptor
 * that lands on the same number.  __wrap_close drops the slot and the
 * Display fd entry before the descriptor is released, so a reused number
 * starts empty.  It needs -Wl,--wrap=close on the same link line.
 * __wrap_dup2 does the same for the destination number, which dup2
 * replaces without a separate close call. */

#if defined(__wasm__) && defined(EM_X11_SIDE_MODULE) && \
    !defined(EM_X11_POLL_ALLOW_BYTE_LOSS)
#error "side module poll.c drops a probed byte; define EM_X11_POLL_ALLOW_BYTE_LOSS"
#endif

#define PEEKBUF_SIZE FD_SETSIZE

static char g_peek_byte[PEEKBUF_SIZE];
static int g_peek_valid[PEEKBUF_SIZE];

/* ---- loss accounting for a link without the read wrapper --------------
 *
 * A build that defined EM_X11_POLL_ALLOW_BYTE_LOSS has no __wrap_read, so
 * the byte the readiness fallback consumed cannot come back.  It is
 * dropped, and these counters make that deliberate and measurable: the
 * byte count, the total probe time, and the worst single probe.  The time
 * starts before the fallback read and ends after the fd flags are
 * restored, which is the work the caller pays for a readiness answer. */

#ifdef EM_X11_POLL_ALLOW_BYTE_LOSS
static unsigned long g_poll_loss_bytes;
static double g_poll_loss_micros;
static double g_poll_loss_max_micros;

static void em_x11_poll_note_loss(double started_ms) {
  double micros = (em_x11_wait_now_ms() - started_ms) * 1000.0;
  if (micros < 0.0)
    micros = 0.0;
  g_poll_loss_bytes++;
  g_poll_loss_micros += micros;
  if (micros > g_poll_loss_max_micros)
    g_poll_loss_max_micros = micros;
}

EMSCRIPTEN_KEEPALIVE
unsigned int em_x11_poll_loss_bytes(void) {
  return (unsigned int)g_poll_loss_bytes;
}

EMSCRIPTEN_KEEPALIVE
double em_x11_poll_loss_micros(void) { return g_poll_loss_micros; }

EMSCRIPTEN_KEEPALIVE
double em_x11_poll_loss_max_micros(void) { return g_poll_loss_max_micros; }

/* A host that logs the counters per request starts each request from zero
 * instead of subtracting an earlier sample, which underflows when the
 * counter wraps and drifts when two readers sample at different times. */
EMSCRIPTEN_KEEPALIVE
void em_x11_poll_loss_reset(void) {
  g_poll_loss_bytes = 0;
  g_poll_loss_micros = 0.0;
  g_poll_loss_max_micros = 0.0;
}
#endif

/* ---- Display fd registry ----------------------------------------------
 *
 * Maps self-pipe read-end fds to their Display*.  poll() uses this to
 * check the ring buffer (non-destructive) instead of reading from the
 * pipe (destructive).  Sized for the single-Display case today; grows
 * trivially when multi-Display lands. */

#define POLL_MAX_DISPLAYS 4

static Display* g_poll_fd_display[FD_SETSIZE];
static int g_poll_display_count;

void em_x11_poll_register_display_fd(int fd, Display* dpy) {
  if (fd >= 0 && fd < FD_SETSIZE && !g_poll_fd_display[fd]) {
    g_poll_fd_display[fd] = dpy;
    g_poll_display_count++;
  }
}

void em_x11_poll_unregister_display_fd(int fd) {
  if (fd >= 0 && fd < FD_SETSIZE && g_poll_fd_display[fd]) {
    g_poll_fd_display[fd] = NULL;
    g_poll_display_count--;
  }
}

static Display* poll_display_for_fd(int fd) {
  if (fd >= 0 && fd < FD_SETSIZE)
    return g_poll_fd_display[fd];
  return NULL;
}

/* ---- fd readiness helpers --------------------------------------------- */

/* Return values for fd_is_readable / fd_is_writable:
 *   >0  — ready (1 = data, 2 = EOF / peer closed)
 *    0  — not ready, no error
 *   -1  — EBADF (fd invalid) → POLLNVAL
 *   -2  — real I/O error → POLLERR */

static int fd_is_readable(int fd) {
  /* Display self-pipe: check ring buffer directly.  This is the
   * authoritative data store — the pipe bytes are just wakeups.
   * A Display fd never reaches EOF through the ring-buffer path
   * (the pipe is local and both ends are owned by the Display). */
  Display* dpy = poll_display_for_fd(fd);
  if (dpy) {
    int has_events = (dpy->event_head != dpy->event_tail);
    return has_events ? 1 : 0;
  }

  /* Validate the fd.  EBADF → POLLNVAL. */
  int flags = fcntl(fd, F_GETFL, 0);
  if (flags == -1)
    return -1;

  /* A byte taken by an earlier probe is still unread, so the fd is
   * readable no matter what the platform says about the queue. */
  if (fd >= 0 && fd < PEEKBUF_SIZE && g_peek_valid[fd])
    return 1;

  /* Non-destructive check: how many bytes are waiting? */
  int nbytes = 0;
  if (ioctl(fd, FIONREAD, &nbytes) == 0)
    return nbytes > 0 ? 1 : 0;

  /* FIONREAD failed — fall back to non-blocking peek read.
   * With a read wrapper the consumed byte goes to the pushback buffer
   * and the real reader retrieves it via __wrap_read().  A build that
   * accepts the loss instead records the drop and the probe time. */
  int saved_flags = flags;
  if (!(flags & O_NONBLOCK))
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

#ifdef EM_X11_POLL_ALLOW_BYTE_LOSS
  double started_ms = em_x11_wait_now_ms();
#endif
  char c;
  ssize_t n = read(fd, &c, 1);

  /* Restore original flags. */
  if (!(saved_flags & O_NONBLOCK))
    fcntl(fd, F_SETFL, saved_flags);

  if (n > 0) {
#ifdef EM_X11_POLL_ALLOW_BYTE_LOSS
    em_x11_poll_note_loss(started_ms);
#else
    if (fd >= 0 && fd < PEEKBUF_SIZE && !g_peek_valid[fd]) {
      g_peek_byte[fd] = c;
      g_peek_valid[fd] = 1;
    }
#endif
    return 1;
  }
  if (n == 0)
    return 2; /* EOF — peer closed → POLLIN | POLLHUP */
  if (errno == EAGAIN || errno == EWOULDBLOCK)
    return 0; /* no data, no error */
  return -2;  /* real error → POLLERR */
}

static int fd_is_writable(int fd) {
  int flags = fcntl(fd, F_GETFL, 0);
  if (flags == -1)
    return -1; /* EBADF → POLLNVAL */

  /* A fd is writable if it was opened with O_WRONLY or O_RDWR and
   * the write path is still live.  We can't detect a full pipe buffer
   * without attempting a write, which would be destructive.  Callers
   * that need strict POLLOUT semantics should use non-blocking writes
   * and handle EAGAIN at the application level — same as on Linux
   * where poll(POLLOUT) doesn't guarantee the next write won't block
   * if another thread consumes the buffer space between poll and write. */
  int accmode = flags & O_ACCMODE;
  return (accmode == O_WRONLY || accmode == O_RDWR) ? 1 : 0;
}

/* ---- signal checkpoint (declared in signal.c) ------------------------- */

extern void em_x11_deliver_pending_signals(void);

/* ---- non-blocking poll ------------------------------------------------ */

static int poll_check(struct pollfd* fds, nfds_t nfds) {
  int ready = 0;

  for (nfds_t i = 0; i < nfds; i++) {
    fds[i].revents = 0;

    if (fds[i].fd < 0)
      continue;

    int readable = -1;
    int writable = -1;
    Display* dpy = poll_display_for_fd(fds[i].fd);

    /* POLLIN / POLLPRI */
    if (fds[i].events & (POLLIN | POLLPRI)) {
      readable = fd_is_readable(fds[i].fd);

      if (readable == 1) {
        /* Data available, not EOF. */
        if (fds[i].events & POLLIN)
          fds[i].revents |= POLLIN;
        if (fds[i].events & POLLPRI)
          fds[i].revents |= POLLPRI;
        ready++;
      } else if (readable == 2) {
        /* EOF — peer closed.  Linux returns POLLIN | POLLHUP. */
        if (fds[i].events & POLLIN)
          fds[i].revents |= (POLLIN | POLLHUP);
        if (fds[i].events & POLLPRI)
          fds[i].revents |= POLLPRI;
        ready++;
      } else if (readable == 0) {
        /* No data.  For non-Display fds whose FIONREAD succeeded
         * (returning 0), the fd might be at EOF — a non-blocking
         * read is the only way to tell.  Display fds never reach
         * EOF through the ring-buffer path. */
        if (!dpy && (fds[i].events & POLLIN)) {
          int flags = fcntl(fds[i].fd, F_GETFL, 0);
          if (flags != -1) {
            if (!(flags & O_NONBLOCK))
              fcntl(fds[i].fd, F_SETFL, flags | O_NONBLOCK);
#ifdef EM_X11_POLL_ALLOW_BYTE_LOSS
            double started_ms = em_x11_wait_now_ms();
#endif
            char c;
            ssize_t n = read(fds[i].fd, &c, 1);
            if (n == 0) {
              fds[i].revents |= (POLLIN | POLLHUP);
              ready++;
            } else if (n > 0) {
#ifdef EM_X11_POLL_ALLOW_BYTE_LOSS
              em_x11_poll_note_loss(started_ms);
#else
              /* Stash the consumed byte. */
              int efd = fds[i].fd;
              if (efd >= 0 && efd < PEEKBUF_SIZE && !g_peek_valid[efd]) {
                g_peek_byte[efd] = c;
                g_peek_valid[efd] = 1;
              }
#endif
              fds[i].revents |= POLLIN;
              ready++;
            }
          }
        }
      } else if (readable == -1) {
        /* EBADF — fd is invalid. */
        fds[i].revents |= POLLNVAL;
        ready++;
        continue;
      } else {
        /* readable == -2: real I/O error. */
        fds[i].revents |= POLLERR;
        ready++;
      }
    }

    /* POLLOUT */
    if (fds[i].events & POLLOUT) {
      writable = fd_is_writable(fds[i].fd);
      if (writable > 0) {
        fds[i].revents |= POLLOUT;
        ready++;
      } else if (writable == -1) {
        fds[i].revents |= POLLNVAL;
        ready++;
      }
    }

    /* Stale POLLNVAL check: fd in set with no events requested but
     * invalid fd.  Linux sets POLLNVAL even when no events are
     * specified (the fd merely being in the poll set is enough). */
    if (!fds[i].revents) {
      int flags = fcntl(fds[i].fd, F_GETFL, 0);
      if (flags == -1) {
        fds[i].revents |= POLLNVAL;
        ready++;
      }
    }
  }

  return ready;
}

/* ---- blocking-poll gate -----------------------------------------------
 *
 * While poll() (or any other Xlib wait) is blocked, the rAF tick in the
 * Tk host must NOT process Tcl events, otherwise it steals the events
 * the inner loop (tkwait/vwait) is waiting for. The wait core keeps a
 * loop frame for the whole wait, so this query stays true across every
 * suspension rather than only inside the sleep call. */

EMSCRIPTEN_KEEPALIVE
int em_x11_is_blocking_in_poll(void) {
  return em_x11_loop_is_blocking() ? 1 : 0;
}

/* ---- yield-via-Python callback -------------------------------------------
 *
 * When the side module imports emscripten_sleep via wasmImports and
 * returns a Promise, JSPI suspends correctly (verified June 2026).
 *
 * A host that would rather suspend through its own asyncio loop installs
 * a replacement here. Both paths are JSPI-capable; the callback exists
 * for the Pyodide and tcldide embedders. */

EMSCRIPTEN_KEEPALIVE
void em_x11_poll_set_yield_fn(void (*fn)(int)) { em_x11_wait_set_yield(fn); }

/* A host that installs a suspension in the global wake table can end it
 * from em_x11_wait_wake(). Declaring that here lets an endless wait back
 * off instead of waking every 5 ms. */
EMSCRIPTEN_KEEPALIVE
void em_x11_poll_set_host_wakeable(int wakeable) {
  em_x11_wait_set_host_wakeable(wakeable != 0);
}

/* ---- poll() -----------------------------------------------------------
 *
 * timeout == 0      → non-blocking: one poll_check, return immediately.
 * timeout >  0      → deadline in ms; wait core suspends until ready.
 * timeout <  0 (-1) → infinite. */

typedef struct {
  struct pollfd* fds;
  nfds_t nfds;
} PollWaitContext;

/* Non-consuming readiness probe. poll_check rewrites revents on every
 * call, which is safe: the caller reads the final revents from the
 * last poll_check issued after the wait reports ready. */
static int poll_wait_probe(void* context) {
  PollWaitContext* wait = context;
  return poll_check(wait->fds, wait->nfds) > 0;
}

int poll(struct pollfd* fds, nfds_t nfds, int timeout) {
  /* Validate inputs (mirrors Linux checks). */
  if (nfds > FD_SETSIZE) {
    errno = EINVAL;
    return -1;
  }
  if (nfds > 0 && !fds) {
    errno = EFAULT;
    return -1;
  }

  /* Non-blocking pass. */
  int ready = poll_check(fds, nfds);
  if (ready > 0 || timeout == 0)
    return ready;

  PollWaitContext wait = {fds, nfds};
  EmX11WaitSpec spec = {
    .probe = poll_wait_probe,
    .context = &wait,
    .timeout_ms = timeout,
    .after_yield = em_x11_deliver_pending_signals,
  };
  EmX11WaitStatus status = em_x11_wait(&spec);

  if (status == EM_X11_WAIT_READY)
    return poll_check(fds, nfds);
  if (status == EM_X11_WAIT_TIMEOUT)
    return 0;

  /* EM_X11_WAIT_SUSPEND: this build has no synchronous backend, so the
   * caller has to retry from the JS event loop. EM_X11_WAIT_REFUSED:
   * the loop stack is full, which means a wait is recursing without
   * returning. Both surface as EINTR, the retryable poll error. */
  errno = EINTR;
  return -1;
}

/* ---- ppoll() ----------------------------------------------------------
 *
 * Identical to poll() except:
 *   - timeout is a struct timespec* (nanosecond precision) instead of int
 *   - sigmask is accepted for API compat; signal delivery is handled
 *     cooperatively via em_x11_deliver_pending_signals() in poll() */

int ppoll(struct pollfd* fds,
          nfds_t nfds,
          const struct timespec* tmo_p,
          const sigset_t* sigmask) {
  (void)sigmask;

  int timeout_ms;
  if (!tmo_p) {
    timeout_ms = -1;
  } else {
    long ms = tmo_p->tv_sec * 1000L + tmo_p->tv_nsec / 1000000L;
    /* Round up sub-millisecond remainders: {0, 500000} → 1 ms. */
    if (tmo_p->tv_nsec % 1000000L > 0)
      ms++;
    if (ms > (long)INT_MAX)
      ms = INT_MAX;
    timeout_ms = (int)ms;
  }

  return poll(fds, nfds, timeout_ms);
}

/* ---- select() ---------------------------------------------------------
 *
 * Converts fd_sets → pollfds, delegates to poll(), converts back.
 * Counts each ready fd per fd_set (a single fd ready in both readfds
 * and writefds counts as 2), matching Linux semantics. */

int select(int nfds,
           fd_set* readfds,
           fd_set* writefds,
           fd_set* exceptfds,
           struct timeval* timeout) {
  if (nfds < 0 || nfds > FD_SETSIZE) {
    errno = EINVAL;
    return -1;
  }

  /* Convert fd_sets → pollfds. */
  struct pollfd pfds[FD_SETSIZE];
  nfds_t pidx = 0;

  for (int fd = 0; fd < nfds && pidx < FD_SETSIZE; fd++) {
    short events = 0;
    if (readfds && FD_ISSET(fd, readfds))
      events |= POLLIN;
    if (writefds && FD_ISSET(fd, writefds))
      events |= POLLOUT;
    if (exceptfds && FD_ISSET(fd, exceptfds))
      events |= POLLPRI;
    if (events) {
      pfds[pidx].fd = fd;
      pfds[pidx].events = events;
      pfds[pidx].revents = 0;
      pidx++;
    }
  }

  /* Clear output fd_sets so we only set bits for ready fds. */
  if (readfds)
    FD_ZERO(readfds);
  if (writefds)
    FD_ZERO(writefds);
  if (exceptfds)
    FD_ZERO(exceptfds);

  /* Convert timeout.  Preserve sub-millisecond intent: {0, 500} →
   * 1 ms (rounding up) rather than 0 (which would mean non-blocking
   * and discard the caller's wait intent). */
  int poll_timeout;
  if (!timeout) {
    poll_timeout = -1;
  } else if (timeout->tv_sec == 0 && timeout->tv_usec == 0) {
    poll_timeout = 0;
  } else {
    poll_timeout = timeout->tv_sec * 1000 + timeout->tv_usec / 1000;
    if (poll_timeout == 0)
      poll_timeout = 1; /* sub-ms: round up to 1 ms */
  }

  int ret = poll(pfds, pidx, poll_timeout);
  if (ret <= 0)
    return ret;

  /* Convert poll results back to fd_sets.  A single fd ready for both
   * read and write counts as 2, matching Linux select() semantics. */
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

/* ---- pselect() --------------------------------------------------------
 *
 * Identical to select() except:
 *   - timeout is a struct timespec* (nanosecond precision)
 *   - sigmask is accepted for API compat; signal delivery is handled
 *     cooperatively via em_x11_deliver_pending_signals() in poll() */

int pselect(int nfds,
            fd_set* readfds,
            fd_set* writefds,
            fd_set* exceptfds,
            const struct timespec* timeout,
            const sigset_t* sigmask) {
  (void)sigmask;

  struct timeval tv;
  struct timeval* tvp = NULL;

  if (timeout) {
    tv.tv_sec = timeout->tv_sec;
    tv.tv_usec = timeout->tv_nsec / 1000;
    if (timeout->tv_nsec % 1000 > 0)
      tv.tv_usec++; /* round up sub-microsecond remainders */
    tvp = &tv;
  }

  return select(nfds, readfds, writefds, exceptfds, tvp);
}

/* ---- __wrap_read: pushback buffer drain ---------------------------------
 *
 * When FIONREAD is unsupported, poll()'s destructive fallback consumes
 * 1 byte to determine readiness.  We stash it in g_peek_byte[fd] and
 * serve it here, so the real reader sees every byte Linux would have
 * delivered — poll() is once again a pure observer.
 *
 * Link with -Wl,--wrap=read to activate.  Without the wrap, this
 * function is dead code and the old limitation (silently lost byte)
 * applies — fine for Display fds, which go through the non-destructive
 * ring-buffer path. */

#ifndef __wasm__
/* Host-side compilation: no-op, the real read() is the system call. */
#else

extern ssize_t __real_read(int fd, void* buf, size_t count);
extern int __real_close(int fd);
extern int __real_dup2(int old_fd, int new_fd);

ssize_t __wrap_read(int fd, void* buf, size_t count) {
  if (fd >= 0 && fd < PEEKBUF_SIZE && g_peek_valid[fd] && count > 0) {
    *(char*)buf = g_peek_byte[fd];
    g_peek_valid[fd] = 0;
    /* If more bytes were requested, chain to __real_read for the rest. */
    if (count > 1) {
      ssize_t tail = __real_read(fd, (char*)buf + 1, count - 1);
      return tail >= 0 ? 1 + tail : 1;
    }
    return 1;
  }
  return __real_read(fd, buf, count);
}

/* ---- __wrap_close: drop a pending pushback byte and the Display entry ----
 *
 * The pushback slot and the Display fd registry are indexed by fd number.
 * A descriptor closed with a probed byte still pending would hand that
 * byte to whichever fd is opened next under the same number, and the
 * reader would take a byte from the dead stream before it could see EOF.
 * The registry entry would make poll() read the dead Display's ring
 * buffer for an unrelated fd.  Clearing both first makes a reused number
 * start clean.
 *
 * Link with -Wl,--wrap=close to activate.  Without the wrap this function
 * is removed by --gc-sections and a reused number can inherit the stale
 * state. */

int __wrap_close(int fd) {
  if (fd >= 0 && fd < PEEKBUF_SIZE) {
    g_peek_valid[fd] = 0;
    em_x11_poll_unregister_display_fd(fd);
  }
  return __real_close(fd);
}

/* ---- __wrap_dup2: clear the state the destination number replaces -------
 *
 * dup2(oldfd, newfd) closes the descriptor that newfd referred to, without
 * going through close().  The pushback slot and the Display registry are
 * keyed by fd number, so the state of that dead descriptor would otherwise
 * stay attached to newfd: a reader would take a byte from the old stream
 * before it could see the new one's data or EOF, and poll would answer
 * from a Display that no longer owns the number.
 *
 * The source slot is left alone.  It still belongs to oldfd, and copying
 * it to newfd would deliver the same probed byte twice, once per fd.
 *
 * Link with -Wl,--wrap=dup2 to activate.  Without the wrap this function
 * is removed by --gc-sections and a replaced destination keeps the stale
 * state. */

int __wrap_dup2(int old_fd, int new_fd) {
  int result = __real_dup2(old_fd, new_fd);
  if (result >= 0 && new_fd != old_fd && new_fd >= 0 &&
      new_fd < PEEKBUF_SIZE) {
    g_peek_valid[new_fd] = 0;
    em_x11_poll_unregister_display_fd(new_fd);
  }
  return result;
}

#endif

/* ---- __wrap_select / __wrap_poll — --wrap linker overrides ---------------
 *
 * Pyodide's main module (pyodide.asm.wasm) has its own strong _select /
 * _poll symbols from Emscripten's libc, which side modules cannot
 * override via {global: true}.  Libraries that call select()/poll()
 * thus reach Emscripten's non-blocking stubs instead of our JSPI
 * implementation.
 *
 * The workaround: link the *caller* (e.g. libtcl8.6.so) with
 * -Wl,--wrap=select -Wl,--wrap=poll.  wasm-ld rewrites every call to
 * `select` → `__wrap_select`, making it an import satisfied by the
 * functions below.  Our __wrap_* are thin trampolines that delegate to
 * the real JSPI-capable implementations in this file.
 *
 * Without the --wrap flag on the caller, these functions are dead code
 * and the original Pyodide-builtin select/poll are used instead. */

int __wrap_select(int nfds,
                  fd_set* readfds,
                  fd_set* writefds,
                  fd_set* exceptfds,
                  struct timeval* timeout) {
  return select(nfds, readfds, writefds, exceptfds, timeout);
}

int __wrap_poll(struct pollfd* fds, nfds_t nfds, int timeout) {
  return poll(fds, nfds, timeout);
}
