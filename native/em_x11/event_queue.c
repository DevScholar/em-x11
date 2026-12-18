/*
 * Event queue: ring buffer + maskable scans + the public XPending /
 * XEventsQueued / XNextEvent entry points. Pure storage layer; no
 * synthesis, no input routing -- those live in event.c (input)
 * and send_event.c (synthetic delivery).
 */

#include "em_x11_internal.h"
#include "wait_core.h"

#include <emscripten.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* Signal delivery at cooperative yield points (signal.c). */
extern void em_x11_deliver_pending_signals(void);

static unsigned long event_serial = 1;

bool em_x11_event_queue_push(Display* dpy, const XEvent* event) {
  /* Every event needs a non-zero, monotonically-increasing serial number.
   * Motif's _XmIsEventUnique checks serial before timestamp; if serial is
   * always zero, the timestamp-only fallback causes keyboard events that
   * arrive in the same millisecond to be discarded as duplicates. */
  ((XEvent*)event)->xany.serial = event_serial++;

  /* Expose coalescing: when the queue already holds an Expose event for
   * the same window, merge the new rectangle into the existing one and
   * bump its count. This mirrors xorg's miSendExposures / miWindowExposures
   * (mi/miexpose.c) which union rectangles and set count to the number of
   * remaining rects. Without this, every XClearArea(exposures=True) during
   * a widget Redisplay pushes a new Expose with count=0; the event loop
   * picks it up, calls Redisplay again (which clears + draws + pushes
   * another Expose), and the cycle never terminates. Each cycle draws
   * anti-aliased text on top of the previous text, making it bolder.
   *
   * By merging same-window Expose events we:
   *  - break the infinite Expose → Redisplay → XClearArea → Expose chain
   *  - deliver at most one Expose per window per event-loop tick
   *  - let the count field accumulate so clients can check `count==0`
   *    before paying for a full redraw (standard Xt practice). */
  if (event->type == Expose) {
    Window w = event->xexpose.window;
    unsigned int cap = EM_X11_EVENT_QUEUE_CAPACITY;
    unsigned int idx = dpy->event_head;
    while (idx != dpy->event_tail) {
      XEvent* ex = &dpy->event_queue[idx];
      if (ex->type == Expose && ex->xexpose.window == w) {
        /* Merge: replace the existing rect with the bounding box of
         * both rects. xorg also unions, not appends (miRectUnion). */
        int nx1 = ex->xexpose.x, ny1 = ex->xexpose.y;
        int nx2 = nx1 + (int)ex->xexpose.width;
        int ny2 = ny1 + (int)ex->xexpose.height;
        int ox1 = event->xexpose.x, oy1 = event->xexpose.y;
        int ox2 = ox1 + (int)event->xexpose.width;
        int oy2 = oy1 + (int)event->xexpose.height;
        if (ox1 < nx1)
          nx1 = ox1;
        if (oy1 < ny1)
          ny1 = oy1;
        if (ox2 > nx2)
          nx2 = ox2;
        if (oy2 > ny2)
          ny2 = oy2;
        ex->xexpose.x = nx1;
        ex->xexpose.y = ny1;
        ex->xexpose.width = (unsigned int)(nx2 - nx1);
        ex->xexpose.height = (unsigned int)(ny2 - ny1);
        /* count=0 tells the client no more Expose events follow for
         * this window. Real X sends count=N-1, N-2, ..., 0 for a
         * batch; incrementing made every coalesced event appear to
         * have more events to follow, starving twm's HandleExpose
         * and Xt's Redisplay forever. */
        ex->xexpose.count = 0;
        return true;
      }
      idx = (idx + 1) % cap;
    }
    /* Fall through: first Expose for this window, push normally. */
  }

  unsigned int next_tail = (dpy->event_tail + 1) % EM_X11_EVENT_QUEUE_CAPACITY;
  if (next_tail == dpy->event_head) {
    EM_ASM(
      {
        var d = Module['emX11Debug'];
        if (d && d.traceQp) {
          console.warn('[em-x11] event queue overflow: conn=' + $0 +
                       ' capacity=' + $1 + ' — events silently dropped');
        }
      },
      dpy->conn_id,
      EM_X11_EVENT_QUEUE_CAPACITY);
    return false;
  }
  dpy->event_queue[dpy->event_tail] = *event;
  dpy->event_tail = next_tail;
  dpy->qlen = (int)em_x11_event_queue_size(dpy);
  /* Wake up any Select() blocking on dpy->fd (libXt's IoWait).
   * The write end is O_NONBLOCK; if the pipe buffer is full we drop
   * the wakeup byte — a full pipe already implies many unprocessed
   * wakeups queued ahead of us, so this write is redundant. */
  if (dpy->wakeup_fd > 0) {
    char byte = 1;
    if (write(dpy->wakeup_fd, &byte, 1) < 0) {
      (void)(errno == EAGAIN || errno == EWOULDBLOCK);
    }
  }
  /* The pipe wakes a select() that is already reading it. A wait that
   * suspended inside the library has nothing to read yet, so it needs the
   * direct signal, otherwise it stays asleep until its interval ends. */
  em_x11_wait_wake();
  return true;
}

bool em_x11_event_queue_pop(Display* dpy, XEvent* out) {
  if (dpy->event_head == dpy->event_tail) {
    return false;
  }
  *out = dpy->event_queue[dpy->event_head];
  /* Mirror the event's UTF-8 text slot into dpy->current_key_text so
   * a subsequent Xutf8LookupString picks up exactly what JS staged
   * for this event. Cheap no-op for non-key events. */
  if (out->type == KeyPress || out->type == KeyRelease) {
    em_x11_xim_capture_pop_text(dpy, dpy->event_head);
  }
  dpy->event_head = (dpy->event_head + 1) % EM_X11_EVENT_QUEUE_CAPACITY;
  dpy->qlen = (int)em_x11_event_queue_size(dpy);
  return true;
}

unsigned int em_x11_event_queue_size(const Display* dpy) {
  if (dpy->event_tail >= dpy->event_head) {
    return dpy->event_tail - dpy->event_head;
  }
  return EM_X11_EVENT_QUEUE_CAPACITY - dpy->event_head + dpy->event_tail;
}

/* Map an event type to the input-mask bit(s) that would select it.
 * Used by XCheckMaskEvent / XMaskEvent to decide whether a queued
 * event satisfies the caller's requested mask. Unmaskable events
 * (ClientMessage, SelectionRequest, etc.) return 0 so they never
 * match a mask-scan. */
static long event_type_to_mask(int type) {
  switch (type) {
    case KeyPress:
      return KeyPressMask;
    case KeyRelease:
      return KeyReleaseMask;
    case ButtonPress:
      return ButtonPressMask;
    case ButtonRelease:
      return ButtonReleaseMask;
    case MotionNotify:
      return PointerMotionMask | ButtonMotionMask;
    case EnterNotify:
      return EnterWindowMask;
    case LeaveNotify:
      return LeaveWindowMask;
    case FocusIn:
    case FocusOut:
      return FocusChangeMask;
    case KeymapNotify:
      return KeymapStateMask;
    case Expose:
      return ExposureMask;
    case VisibilityNotify:
      return VisibilityChangeMask;
    case CreateNotify:
      return SubstructureNotifyMask;
    case DestroyNotify:
    case UnmapNotify:
    case MapNotify:
    case ReparentNotify:
    case ConfigureNotify:
    case GravityNotify:
    case CirculateNotify:
      return StructureNotifyMask | SubstructureNotifyMask;
    case MapRequest:
    case ConfigureRequest:
    case CirculateRequest:
      return SubstructureRedirectMask;
    case ResizeRequest:
      return ResizeRedirectMask;
    case PropertyNotify:
      return PropertyChangeMask;
    case ColormapNotify:
      return ColormapChangeMask;
    default:
      return 0;
  }
}

/* Remove the slot at `idx` from the ring, shifting everything that
 * follows it down by one. `idx` must lie in the range [head, tail). */
static void queue_remove_at(Display* dpy, unsigned int idx) {
  unsigned int cap = EM_X11_EVENT_QUEUE_CAPACITY;
  unsigned int cur = idx;
  for (;;) {
    unsigned int next = (cur + 1) % cap;
    if (next == dpy->event_tail)
      break;
    dpy->event_queue[cur] = dpy->event_queue[next];
    cur = next;
  }
  dpy->event_tail = (dpy->event_tail + cap - 1) % cap;
  dpy->qlen = (int)em_x11_event_queue_size(dpy);
}

bool em_x11_event_queue_peek_match(Display* dpy, long mask, XEvent* out) {
  unsigned int cap = EM_X11_EVENT_QUEUE_CAPACITY;
  unsigned int n = em_x11_event_queue_size(dpy);
  for (unsigned int i = 0; i < n; i++) {
    unsigned int idx = (dpy->event_head + i) % cap;
    if (event_type_to_mask(dpy->event_queue[idx].type) & mask) {
      if (out)
        *out = dpy->event_queue[idx];
      queue_remove_at(dpy, idx);
      return true;
    }
  }
  return false;
}

bool em_x11_event_queue_peek_typed(Display* dpy,
                                   Window w,
                                   int type,
                                   XEvent* out) {
  unsigned int cap = EM_X11_EVENT_QUEUE_CAPACITY;
  unsigned int n = em_x11_event_queue_size(dpy);
  for (unsigned int i = 0; i < n; i++) {
    unsigned int idx = (dpy->event_head + i) % cap;
    const XEvent* ev = &dpy->event_queue[idx];
    if (ev->type == type && ev->xany.window == w) {
      if (out)
        *out = *ev;
      queue_remove_at(dpy, idx);
      return true;
    }
  }
  return false;
}

int XPending(Display* display) { return (int)em_x11_event_queue_size(display); }

/* Non-consuming probe shared by the blocking entry points. */
static int display_has_event(void* context) {
  Display* display = context;
  return em_x11_event_queue_size(display) > 0;
}

int XEventsQueued(Display* display, int mode) {
  /* In a real X connection, QueuedAfterReading reads bytes from the socket
   * into the local queue. Our events arrive via em_x11_event_queue_push
   * (called by the JS host), but the self-pipe wakeup bytes accumulate on
   * dpy->fd. Drain them here so the next Select() can block cleanly. */
  if (mode != QueuedAlready && display->fd > 0) {
    char buf[64];
    while (read(display->fd, buf, sizeof(buf)) > 0) {
    }
  }
  return (int)em_x11_event_queue_size(display);
}

int XNextEvent(Display* display, XEvent* event_return) {
  /* Real XNextEvent calls _XReadEvents(dpy) when the queue is empty,
   * blocking on the socket. Here the wait core suspends via JSPI and
   * lets the host push events, so the call still returns only once an
   * event is queued.
   *
   * A build without JSPI cannot block: the wait reports SUSPEND, the
   * event is zeroed, and the caller is expected to drive the loop from
   * JS through emX11.display.waitForEvents(). Returning a stale event
   * would be worse than returning none. */
  if (em_x11_event_queue_size(display) == 0) {
    EmX11WaitSpec spec = {
      .probe = display_has_event,
      .context = display,
      .timeout_ms = -1,
      .after_yield = em_x11_deliver_pending_signals,
    };
    if (em_x11_wait(&spec) != EM_X11_WAIT_READY) {
      memset(event_return, 0, sizeof(*event_return));
      return 0;
    }
  }
  em_x11_event_queue_pop(display, event_return);
  /* Drain wakeup bytes so the next Select() blocks cleanly. */
  if (em_x11_event_queue_size(display) == 0 && display->fd > 0) {
    char buf[64];
    while (read(display->fd, buf, sizeof(buf)) > 0) {
    }
  }
  EM_ASM(
    {
      var d = Module['emX11Debug'];
      if (d && d.traceNext) {
        console.log('[c-next] XNextEvent conn=' + $1 + ' type=' + $2 + ' win=' +
                    ($3 >>> 0));
      }
    },
    1,
    display->conn_id,
    event_return->type,
    event_return->xany.window);
  return 0;
}

/* -- Event helpers -- */

Bool XFilterEvent(XEvent* event, Window w) {
  return em_x11_xim_filter_event(event, w);
}

Bool XCheckIfEvent(Display* dpy,
                   XEvent* event_return,
                   Bool (*predicate)(Display*, XEvent*, XPointer),
                   XPointer arg) {
  if (!dpy || !event_return || !predicate)
    return False;
  unsigned int i = dpy->event_head;
  while (i != dpy->event_tail) {
    XEvent* e = &dpy->event_queue[i];
    if (predicate(dpy, e, arg)) {
      *event_return = *e;
      queue_remove_at(dpy, i);
      return True;
    }
    i = (i + 1) % EM_X11_EVENT_QUEUE_CAPACITY;
  }
  return False;
}

typedef struct {
  Display* dpy;
  Bool (*predicate)(Display*, XEvent*, XPointer);
  XPointer arg;
} IfEventWaitContext;

/* Scans without removing, so the XCheckIfEvent call after a READY result
 * still finds the event. */
static int if_event_probe(void* context) {
  IfEventWaitContext* wait = context;
  unsigned int i = wait->dpy->event_head;
  while (i != wait->dpy->event_tail) {
    if (wait->predicate(wait->dpy, &wait->dpy->event_queue[i], wait->arg))
      return 1;
    i = (i + 1) % EM_X11_EVENT_QUEUE_CAPACITY;
  }
  return 0;
}

int XIfEvent(Display* dpy,
             XEvent* event_return,
             Bool (*predicate)(Display*, XEvent*, XPointer),
             XPointer arg) {
  /* Real XIfEvent blocks in _XReadEvents when no matching event is
   * queued. The wait core suspends via JSPI and re-probes on every
   * wakeup. */
  IfEventWaitContext wait = {dpy, predicate, arg};
  EmX11WaitSpec spec = {
    .probe = if_event_probe,
    .context = &wait,
    .timeout_ms = -1,
    .after_yield = em_x11_deliver_pending_signals,
  };
  if (em_x11_wait(&spec) != EM_X11_WAIT_READY)
    return 0;
  XCheckIfEvent(dpy, event_return, predicate, arg);
  return 0;
}

int XPeekEvent(Display* dpy, XEvent* event_return) {
  /* Real XPeekEvent calls _XReadEvents(dpy) when the queue is empty
   * and blocks. Same wait as XNextEvent, but the event stays queued. */
  if (!display_has_event(dpy)) {
    EmX11WaitSpec spec = {
      .probe = display_has_event,
      .context = dpy,
      .timeout_ms = -1,
      .after_yield = em_x11_deliver_pending_signals,
    };
    if (em_x11_wait(&spec) != EM_X11_WAIT_READY) {
      memset(event_return, 0, sizeof(*event_return));
      return 0;
    }
  }
  *event_return = dpy->event_queue[dpy->event_head];
  return 0;
}

int XPutBackEvent(Display* dpy, XEvent* event) {
  if (!dpy || !event)
    return 0;
  dpy->event_head = (dpy->event_head + EM_X11_EVENT_QUEUE_CAPACITY - 1) %
                    EM_X11_EVENT_QUEUE_CAPACITY;
  dpy->event_queue[dpy->event_head] = *event;
  return 1;
}

static int XSynchronize_noop(Display* dpy) {
  (void)dpy;
  return 0;
}

int (*XSynchronize(Display* dpy, Bool onoff))(Display*) {
  (void)dpy;
  (void)onoff;
  return XSynchronize_noop;
}

Bool XCheckMaskEvent(Display* dpy, long event_mask, XEvent* ev) {
  return em_x11_event_queue_peek_match(dpy, event_mask, ev) ? True : False;
}

Bool XCheckTypedWindowEvent(Display* dpy,
                            Window w,
                            int event_type,
                            XEvent* ev) {
  return em_x11_event_queue_peek_typed(dpy, w, event_type, ev) ? True : False;
}

typedef struct {
  Display* dpy;
  long event_mask;
} MaskEventWaitContext;

/* Scans without removing; XMaskEvent consumes the event after READY. */
static int mask_event_probe(void* context) {
  MaskEventWaitContext* wait = context;
  unsigned int cap = EM_X11_EVENT_QUEUE_CAPACITY;
  unsigned int count = em_x11_event_queue_size(wait->dpy);
  for (unsigned int i = 0; i < count; i++) {
    unsigned int idx = (wait->dpy->event_head + i) % cap;
    if (event_type_to_mask(wait->dpy->event_queue[idx].type) & wait->event_mask)
      return 1;
  }
  return 0;
}

int XMaskEvent(Display* dpy, long event_mask, XEvent* ev) {
  MaskEventWaitContext wait = {dpy, event_mask};
  EmX11WaitSpec spec = {
    .probe = mask_event_probe,
    .context = &wait,
    .timeout_ms = -1,
    .after_yield = em_x11_deliver_pending_signals,
  };
  if (em_x11_wait(&spec) != EM_X11_WAIT_READY) {
    memset(ev, 0, sizeof(*ev));
    return 0;
  }
  em_x11_event_queue_peek_match(dpy, event_mask, ev);
  EM_ASM(
    {
      var d = Module['emX11Debug'];
      if (d && d.traceMask) {
        console.log('[c-mask] XMaskEvent conn=' + $0 + ' mask=0x' +
                    ($1 >>> 0).toString(16) + ' found type=' + $2 + ' win=' +
                    ($3 >>> 0));
      }
    },
    dpy->conn_id,
    event_mask,
    ev->type,
    ev->xany.window);
  return 0;
}

/* ---- JS-facing wait helper ---------------------------------------------
 *
 * em_x11_pump_step is the polling half of the wait, for builds without
 * JSPI where nothing in C can suspend. It delivers pending signals and
 * reports the queue depth without blocking, so an async host loop can
 * call it, await a task, and call it again until an event shows up.
 * Under JSPI the C side blocks by itself and this is only an observer.
 *
 * See emX11.display.waitForEvents() in src/api/display.ts. */

EMSCRIPTEN_KEEPALIVE
int em_x11_pump_step(Display* display) {
  em_x11_apply_pending_screen_size();
  em_x11_deliver_pending_signals();
  return (int)em_x11_event_queue_size(display);
}
