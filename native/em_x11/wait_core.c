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
  bool released_eval = false;
  if (g_loop_depth > 0) {
    released_eval = g_loop_stack[g_loop_depth - 1] == EM_X11_LOOP_EVAL;
    g_loop_depth--;
  }
  g_loop_stack[g_loop_depth] = EM_X11_LOOP_NONE;
  /* An evaluation frees the interpreter on this turn, and a queued
   * evaluation waits on exactly that. Waking here is what turns its retry
   * from a sleep into an event. */
  if (released_eval)
    em_x11_wait_wake();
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
   * whole scheduler tick. A wake-capable endless wait does not use this
   * table at all; it keeps 5 as the interval for the one host shape that
   * cannot be woken. */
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
/* A yield that replaces the library sleep keeps the library's wake
 * contract unless the host explicitly says it cannot be woken. */
static bool g_host_wakeable = true;
#endif

void em_x11_wait_set_yield(EmX11WaitYield fn) {
#if EM_X11_HAVE_JSPI
  g_wait_yield = fn;
#else
  (void)fn;
#endif
}

void em_x11_wait_set_host_wakeable(bool wakeable) {
#if EM_X11_HAVE_JSPI
  g_host_wakeable = wakeable;
#else
  (void)wakeable;
#endif
}

/* Screen apply hook. Runs on every probe so a client that resumes from a
 * suspension picks up a host resize that landed while it slept. */
static EmX11ScreenApply g_screen_apply;

void em_x11_wait_set_screen_apply(EmX11ScreenApply fn) { g_screen_apply = fn; }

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

/* ---- wake slot ---------------------------------------------------------
 *
 * A wait that suspends leaves the browser free to run the code that makes
 * its probe true. That producer calls em_x11_wait_wake(), which resolves
 * every live suspension instead of letting it run to a deadline, so a
 * wait with no timer still returns on the same turn an event lands.
 *
 * The slot is a list rather than a single resolver because two waits can
 * be live at once. A Tk client blocked in its notifier and a host awaiting
 * the same dialog from its own stack are both suspended, and both have to
 * re-probe when an event arrives, or one of them keeps a stale answer. A
 * wake is broadcast for that reason. */

#if !defined(EM_X11_SIDE_MODULE)
EM_ASYNC_JS(int, em_x11_js_wait_wakeable, (int ms), {
  return await new Promise(function (resolve) {
    var waiters =
      globalThis['emX11WakeWaiters'] || (globalThis['emX11WakeWaiters'] = []);
    var entry = null;
    var timer = 0;
    function drop() {
      var at = waiters.indexOf(entry);
      if (at >= 0) waiters.splice(at, 1);
    }
    /* A negative interval means the suspension has no timer. Only the
     * wake path resolves it, which is what an endless idle wait needs. */
    if (ms >= 0) {
      timer = setTimeout(function () {
        drop();
        resolve(0);
      }, ms);
    }
    entry = function (woken) {
      if (timer) clearTimeout(timer);
      drop();
      resolve(woken);
    };
    waiters.push(entry);
  });
});
#endif

/* Synchronous on purpose. A side module cannot import the async sleep, but
 * Emscripten's dynamic loader does register the EM_JS body the module
 * carries, so this call resolves. A host whose own sleep registers its
 * resolver in the same table gets woken through it, which is what lets a
 * side module end a suspension instead of sleeping out the interval. */
EM_JS(int, em_x11_js_wait_wake, (void), {
  var waiters = globalThis['emX11WakeWaiters'];
  if (!waiters || waiters.length === 0) return 0;
  var live = waiters.slice();
  for (var i = 0; i < live.length; i++) live[i](1);
  return live.length;
});

static unsigned int g_wake_calls;
static unsigned int g_wake_merged;
static bool g_wake_pending;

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

/* An endless wait that a producer can end arms the suspension once and
 * lets em_x11_wait_wake() end it. There is no interval to back off and no
 * poll to run while idle: the wake is the only thing that resumes the
 * stack. A wait with a deadline keeps the interval table, because the
 * deadline has to be observed even when nothing signals.
 *
 * A host suspension that is not registered in the wake table keeps the
 * table on an endless wait too. Nothing else could end it, so a fixed
 * interval is the only correct choice there. */
static EmX11WaitStatus suspend_until_ready(const EmX11WaitSpec* spec) {
  bool infinite = spec->timeout_ms < 0;
  double deadline =
    infinite ? 0.0 : em_x11_wait_now_ms() + (double)spec->timeout_ms;
  bool host_suspends = g_wait_yield != NULL;

  for (;;) {
    double remaining = infinite ? -1.0 : deadline - em_x11_wait_now_ms();
    int interval = (int)em_x11_wait_interval_ms(remaining);
    if (interval == 0)
      return EM_X11_WAIT_TIMEOUT;

    /* Only a suspension the wake path can reach may drop its timer. */
    if (infinite && (!host_suspends || g_host_wakeable))
      interval = EM_X11_WAIT_EVENT_ONLY;

    if (g_wake_pending) {
      /* A producer signalled after the previous probe. Probing now is both
       * cheaper and sooner than sleeping out an interval. */
      g_wake_pending = false;
    } else if (host_suspends) {
      g_wait_yield(interval);
    } else {
#if defined(EM_X11_SIDE_MODULE)
      /* The host owns this sleep. A host that registers the sleep's
       * resolver in globalThis.emX11WakeWaiters makes the wake below end
       * it early; one that does not leaves the interval in charge. */
      emscripten_sleep(interval);
#else
      em_x11_js_wait_wakeable(interval);
#endif
    }

    /* Signal handlers fire at cooperative points, so a SIGALRM timer
     * callback installed by Tcl runs here even when the caller is stuck
     * inside XNextEvent. */
    if (spec->after_yield)
      spec->after_yield();

    /* A host resize that landed while this stack slept is applied here,
     * on the resumed wasm stack, before the probe decides whether the
     * wait is done. */
    if (g_screen_apply)
      g_screen_apply();

    /* One bounded round of event work, then the probe. A timer flood can
     * make this round expensive but never unbounded, so the exit
     * condition is still observed on every wakeup. */
    service_round(spec);
    g_round_count++;

    /* Cleared before the probe: a producer that runs after this point
     * sets the flag again and is honoured on the next round. */
    g_wake_pending = false;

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

void em_x11_wait_wake(void) {
#if EM_X11_HAVE_JSPI
  g_wake_calls++;
  if (g_wake_pending)
    g_wake_merged++;
  g_wake_pending = true;
  em_x11_js_wait_wake();
#endif
}

unsigned int em_x11_wait_wake_count(void) {
#if EM_X11_HAVE_JSPI
  return g_wake_calls;
#else
  return 0;
#endif
}

unsigned int em_x11_wait_merged_count(void) {
#if EM_X11_HAVE_JSPI
  return g_wake_merged;
#else
  return 0;
#endif
}

/* The wait body without a loop frame. A caller that does not own the
 * event stream uses it so the frame stack keeps describing the stack that
 * is actually dispatching. A suspended owner pops its own frame from a
 * different JS stack, so an extra frame on top would make that pop take
 * the wrong entry. */
static EmX11WaitStatus run_wait(const EmX11WaitSpec* spec) {
#if EM_X11_HAVE_JSPI
  g_round_count = 0;
  g_max_round_events = 0;
  g_wake_calls = 0;
  g_wake_merged = 0;
  g_wake_pending = false;
#endif

  if (g_screen_apply)
    g_screen_apply();
  if (spec->probe(spec->context))
    return EM_X11_WAIT_READY;
  if (spec->timeout_ms == 0)
    return EM_X11_WAIT_TIMEOUT;
#if EM_X11_HAVE_JSPI
  return suspend_until_ready(spec);
#else
  report_missing_backend();
  return EM_X11_WAIT_SUSPEND;
#endif
}

EmX11WaitStatus em_x11_wait_unframed(const EmX11WaitSpec* spec) {
  if (!spec || !spec->probe)
    return EM_X11_WAIT_TIMEOUT;
  return run_wait(spec);
}

EmX11WaitStatus em_x11_wait(const EmX11WaitSpec* spec) {
  if (!spec || !spec->probe)
    return EM_X11_WAIT_TIMEOUT;

  if (!em_x11_loop_enter(EM_X11_LOOP_BLOCKING))
    return EM_X11_WAIT_REFUSED;

  EmX11WaitStatus status = run_wait(spec);
  em_x11_loop_leave();
  return status;
}
