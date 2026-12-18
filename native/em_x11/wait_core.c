/*
 * Wait core implementation. See wait_core.h for the contract.
 *
 * The file is intentionally free of X11 and Display dependencies: the
 * poll/event-queue callers pass a probe closure, which keeps the wait
 * policy testable in isolation and usable by the Tcl notifier without
 * dragging in the Display machinery.
 */

#include "wait_core.h"

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#else
#include <stdio.h>
#include <time.h>
#endif

/* Every consumer in this tree links with -sJSPI=1, so suspension is the
 * default under Emscripten. A build that targets a runtime without JSPI
 * passes -DEM_X11_HAVE_JSPI=0 and gets the polling backend. */
#if defined(__EMSCRIPTEN__)
#ifndef EM_X11_HAVE_JSPI
#define EM_X11_HAVE_JSPI 1
#endif
#else
#define EM_X11_HAVE_JSPI 0
#endif

#if defined(__EMSCRIPTEN__)
#define EM_X11_EXPORT EMSCRIPTEN_KEEPALIVE
#else
#define EM_X11_EXPORT
#endif

/* ---- loop ownership --------------------------------------------------- */

static EmX11LoopKind g_loop_stack[EM_X11_LOOP_MAX_DEPTH];
static unsigned int g_loop_depth;

bool em_x11_loop_enter(EmX11LoopKind kind) {
  if (kind == EM_X11_LOOP_NONE)
    return false;
  if (g_loop_depth >= EM_X11_LOOP_MAX_DEPTH)
    return false;
  /* Both gates below refuse instead of logging. Every refused entry is
   * a caller that would otherwise dispatch events another frame is
   * waiting for. */
  if (kind == EM_X11_LOOP_OUTER) {
    /* An outer pump may not run while a nested or blocking frame owns the
     * loop. This is the event-stealing path that leaves tkwait and
     * tk_messageBox waiting forever. It also may not run under an
     * evaluation, which owns the interpreter until it returns. */
    if (em_x11_loop_is_blocking() || em_x11_loop_is_evaluating())
      return false;
  } else if (kind == EM_X11_LOOP_EVAL) {
    /* One evaluation at a time. A second entry arrives while Tk is
     * suspended inside a dialog, with Tcl_Eval still on the wasm stack,
     * and Tcl does not support re-entering it from another stack. A
     * blocking frame without an evaluation frame is the host awaiting a
     * dialog from its own stack, which owns the loop just the same. */
    if (em_x11_loop_is_evaluating() || em_x11_loop_is_blocking())
      return false;
  }
  g_loop_stack[g_loop_depth++] = kind;
  return true;
}

void em_x11_loop_leave(void) {
  if (g_loop_depth > 0)
    g_loop_depth--;
  g_loop_stack[g_loop_depth] = EM_X11_LOOP_NONE;
}

EmX11LoopKind em_x11_loop_kind(void) {
  if (g_loop_depth == 0)
    return EM_X11_LOOP_NONE;
  return g_loop_stack[g_loop_depth - 1];
}

unsigned int em_x11_loop_depth(void) { return g_loop_depth; }

bool em_x11_loop_is_blocking(void) {
  for (unsigned int i = 0; i < g_loop_depth; i++) {
    if (g_loop_stack[i] == EM_X11_LOOP_BLOCKING)
      return true;
  }
  return false;
}

bool em_x11_loop_is_evaluating(void) {
  for (unsigned int i = 0; i < g_loop_depth; i++) {
    if (g_loop_stack[i] == EM_X11_LOOP_EVAL)
      return true;
  }
  return false;
}

/* ---- clock and interval policy ---------------------------------------- */

double em_x11_wait_now_ms(void) {
#if defined(__EMSCRIPTEN__)
  return emscripten_get_now();
#else
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (double)now.tv_sec * 1000.0 + (double)now.tv_nsec / 1000000.0;
#endif
}

unsigned int em_x11_wait_interval_ms(double remaining_ms) {
  /* A negative remaining means "no deadline". The intervals keep the
   * wakeup rate at or below 1 kHz while the deadline is far away, and
   * tighten as it approaches so a short timeout is not overshot by a
   * whole scheduler tick. */
  if (remaining_ms < 0.0)
    return 5;
  if (remaining_ms > 50.0)
    return 10;
  if (remaining_ms > 5.0)
    return 2;
  if (remaining_ms > 0.0)
    return 1;
  return 0;
}

/* ---- backend ---------------------------------------------------------- */

EM_X11_EXPORT
bool em_x11_wait_backend_is_sync(void) { return EM_X11_HAVE_JSPI != 0; }

/* Host-supplied suspension point. Used by the pyodide-tk side module and
 * by tcldide, which both prefer awaiting their own asyncio loop over
 * Emscripten's scheduler. Nothing suspends without JSPI, so the hook is
 * stored only in that build. */
#if EM_X11_HAVE_JSPI
static EmX11WaitYield g_wait_yield;
#endif

void em_x11_wait_set_yield(EmX11WaitYield fn) {
#if EM_X11_HAVE_JSPI
  g_wait_yield = fn;
#else
  (void)fn;
#endif
}

#if !EM_X11_HAVE_JSPI
static bool g_missing_backend_reported;

/* A blocking call in a build without JSPI cannot be served. Report it
 * once with the fix, then let the caller surface a retryable error
 * instead of spinning in C and pinning the worker. */
static void report_missing_backend(void) {
  if (g_missing_backend_reported)
    return;
  g_missing_backend_reported = true;
#if defined(__EMSCRIPTEN__)
  EM_ASM({
    console.error('[em-x11] blocking Xlib call in a build without JSPI. ' +
                  'Link with -sJSPI=1, or drive the loop from JS with ' +
                  'emX11.display.waitForEvents().');
  });
#else
  fprintf(stderr,
          "[em-x11] blocking Xlib call in a build without JSPI. "
          "Link with -sJSPI=1, or drive the loop from JS with "
          "emX11.display.waitForEvents().\n");
#endif
}
#endif

#if EM_X11_HAVE_JSPI
static unsigned int g_round_count;
static unsigned int g_max_round_events;

/* Services at most `event_budget` queued events and reports how many it
 * handled. The cap lives here rather than in the service so that a
 * greedy dispatcher cannot keep the probe from running: whatever the
 * service does, the caller probes right after this returns. */
static unsigned int service_round(const EmX11WaitSpec* spec) {
  if (!spec->service)
    return 0;

  int budget =
    spec->event_budget > 0 ? spec->event_budget : EM_X11_WAIT_DEFAULT_EVENT_BUDGET;
  unsigned int handled = 0;
  while (handled < (unsigned int)budget && spec->service(spec->context))
    handled++;

  if (handled > g_max_round_events)
    g_max_round_events = handled;
  return handled;
}

/* Suspends the wasm stack between probes. Only reached from em_x11_wait,
 * which already owns a loop frame, so the depth stays constant across
 * the suspension and the outer pump gate stays closed. */
static EmX11WaitStatus suspend_until_ready(const EmX11WaitSpec* spec) {
  bool infinite = spec->timeout_ms < 0;
  double deadline =
    infinite ? 0.0 : em_x11_wait_now_ms() + (double)spec->timeout_ms;

  for (;;) {
    double remaining = infinite ? -1.0 : deadline - em_x11_wait_now_ms();
    unsigned int interval = em_x11_wait_interval_ms(remaining);
    if (interval == 0)
      return EM_X11_WAIT_TIMEOUT;

    if (g_wait_yield)
      g_wait_yield((int)interval);
    else
      emscripten_sleep(interval);

    /* Signal handlers fire at cooperative points, so a SIGALRM timer
     * callback installed by Tcl runs here even when the caller is stuck
     * inside XNextEvent. */
    if (spec->after_yield)
      spec->after_yield();

    /* One bounded round of event work, then the probe. A timer flood can
     * make this round expensive but never unbounded, so the exit
     * condition is still observed on every wakeup. */
    service_round(spec);
    g_round_count++;

    if (spec->probe(spec->context))
      return EM_X11_WAIT_READY;
    if (!infinite && em_x11_wait_now_ms() >= deadline)
      return EM_X11_WAIT_TIMEOUT;
  }
}
#endif

unsigned int em_x11_wait_round_count(void) {
#if EM_X11_HAVE_JSPI
  return g_round_count;
#else
  return 0;
#endif
}

unsigned int em_x11_wait_max_round_events(void) {
#if EM_X11_HAVE_JSPI
  return g_max_round_events;
#else
  return 0;
#endif
}

EmX11WaitStatus em_x11_wait(const EmX11WaitSpec* spec) {
  if (!spec || !spec->probe)
    return EM_X11_WAIT_TIMEOUT;

  if (!em_x11_loop_enter(EM_X11_LOOP_BLOCKING))
    return EM_X11_WAIT_REFUSED;

#if EM_X11_HAVE_JSPI
  g_round_count = 0;
  g_max_round_events = 0;
#endif

  EmX11WaitStatus status = EM_X11_WAIT_TIMEOUT;
  if (spec->probe(spec->context)) {
    status = EM_X11_WAIT_READY;
  } else if (spec->timeout_ms != 0) {
#if EM_X11_HAVE_JSPI
    status = suspend_until_ready(spec);
#else
    report_missing_backend();
    status = EM_X11_WAIT_SUSPEND;
#endif
  }

  em_x11_loop_leave();
  return status;
}
