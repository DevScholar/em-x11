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

#include "wait_core.h"

#include <emscripten.h>

static int g_pending;
static int g_consumed;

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
void probe_push_event(void) { g_pending++; }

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

int main(void) { return 0; }
