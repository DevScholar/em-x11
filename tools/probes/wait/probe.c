/*
 * Headless probe for native/em_x11/wait_core.c.
 *
 * The probe stands in for a Tk client: an outer loop, a modal dialog
 * with a nested loop, and events arriving from JS. It exercises only
 * the wait core, so it links without X11 and can run in a page and in
 * a Worker.
 *
 * Not part of the library. Built by build.sh.
 */

#include "em_x11_internal.h"

#include <emscripten.h>

static int g_pending;
static int g_consumed;
static int g_dispatched;

static int probe_pending(void* context) {
  (void)context;
  return g_pending > 0;
}

static int probe_take(void) {
  if (g_pending <= 0)
    return 0;
  g_pending--;
  g_consumed++;
  return 1;
}

EMSCRIPTEN_KEEPALIVE
void probe_push_event(void) {
  g_pending++;
  /* Same call the library makes from em_x11_event_queue_push. Without it
   * a suspended wait only notices this event when its interval ends. */
  em_x11_wait_wake();
}

EMSCRIPTEN_KEEPALIVE
int probe_wake_count(void) { return (int)em_x11_wait_wake_count(); }

EMSCRIPTEN_KEEPALIVE
int probe_wake_merged(void) { return (int)em_x11_wait_merged_count(); }

EMSCRIPTEN_KEEPALIVE
int probe_consumed(void) { return g_consumed; }

EMSCRIPTEN_KEEPALIVE
int probe_sync(void) { return em_x11_wait_backend_is_sync() ? 1 : 0; }

EMSCRIPTEN_KEEPALIVE
int probe_depth(void) { return (int)em_x11_loop_depth(); }

EMSCRIPTEN_KEEPALIVE
int probe_blocking(void) { return em_x11_loop_is_blocking() ? 1 : 0; }

EMSCRIPTEN_KEEPALIVE
int probe_enter_outer(void) {
  return em_x11_loop_enter(EM_X11_LOOP_OUTER) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE
void probe_leave(void) { em_x11_loop_leave(); }

/* One wait cycle. Returns the EmX11WaitStatus value as a number. */
EMSCRIPTEN_KEEPALIVE
int probe_wait(int timeout_ms) {
  EmX11WaitSpec spec = {probe_pending, 0, timeout_ms, 0};
  EmX11WaitStatus status = em_x11_wait(&spec);
  if (status == EM_X11_WAIT_READY)
    probe_take();
  return (int)status;
}

/* Nested loop, the shape tkwait and tk_messageBox use: a handler opens
 * a dialog and waits inside it while the outer loop is still on the
 * stack. Returns the wait status, or -1 when the frame was refused. */
EMSCRIPTEN_KEEPALIVE
int probe_dialog(int timeout_ms) {
  if (!em_x11_loop_enter(EM_X11_LOOP_NESTED))
    return -1;
  int status = probe_wait(timeout_ms);
  em_x11_loop_leave();
  return status;
}

/* Evaluation frame, the shape tcldide_eval uses under Tk. It holds the
 * interpreter and the event stream until the eval returns, including a
 * dialog the eval suspends inside. */
EMSCRIPTEN_KEEPALIVE
int probe_eval_enter(void) {
  return em_x11_loop_enter(EM_X11_LOOP_EVAL) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE
void probe_eval_leave(void) { em_x11_loop_leave(); }

EMSCRIPTEN_KEEPALIVE
int probe_evaluating(void) { return em_x11_loop_is_evaluating() ? 1 : 0; }

/* Wait for the interpreter to be free. The gate is the one a queued
 * evaluation uses: no evaluation frame, and no blocking frame either.
 * The wait itself pushes no frame, because the owner pops its frame from
 * another JS stack. */
static int probe_no_eval(void* context) {
  (void)context;
  return !em_x11_loop_is_evaluating() && !em_x11_loop_is_blocking();
}

EMSCRIPTEN_KEEPALIVE
int probe_wait_for_eval_release(int timeout_ms) {
  EmX11WaitSpec spec = {probe_no_eval, 0, timeout_ms, 0};
  return (int)em_x11_wait_unframed(&spec);
}

int main(void) { return 0; }

/* ---- event budget ------------------------------------------------------
 *
 * The service below is what a nested-loop dispatcher looks like from the
 * wait core's point of view: one event per call, 1 when it handled one
 * and 0 when the queue is empty. The core decides how many calls happen
 * between two probes. */

static int probe_service(void* context) {
  (void)context;
  if (g_pending <= 0)
    return 0;
  g_pending--;
  g_dispatched++;
  return 1;
}

EMSCRIPTEN_KEEPALIVE
int probe_wait_window_budgeted(unsigned int window, int timeout_ms, int budget) {
  return (int)em_x11_wait_for_window((Window)window, timeout_ms, probe_service,
                                     budget);
}

EMSCRIPTEN_KEEPALIVE
int probe_round_count(void) { return (int)em_x11_wait_round_count(); }

EMSCRIPTEN_KEEPALIVE
int probe_max_round_events(void) { return (int)em_x11_wait_max_round_events(); }

EMSCRIPTEN_KEEPALIVE
int probe_dispatched(void) { return g_dispatched; }

EMSCRIPTEN_KEEPALIVE
void probe_reset_dispatched(void) { g_dispatched = 0; }

EMSCRIPTEN_KEEPALIVE
int probe_pending_count(void) { return g_pending; }

