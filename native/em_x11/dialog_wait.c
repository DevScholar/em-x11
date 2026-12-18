/*
 * Dialog wait: block until a client window is destroyed.
 *
 * Tk's tk_messageBox maps a dialog window and runs tkwait on it; the
 * call returns when the dialog destroys that window. A host that wants
 * to await the same moment from JS needs a suspension point it can
 * await, so this entry goes through the wait core instead of polling
 * from JS.
 *
 * The host calls it on its own wasm stack while the client's main loop
 * keeps running underneath. That is the same shape as the existing
 * em_x11_push_* bridges: a suspended wasm stack accepts new calls, and
 * the client's handlers keep destroying windows while the host waits.
 *
 * The window argument is the XID the Tk dialog was mapped with. The
 * Display is the per-module singleton, which is what the rest of the
 * library uses.
 */

#include "em_x11_internal.h"
#include "wait_core.h"

#include <emscripten.h>

typedef struct {
  Display* display;
  Window window;
} WindowGoneContext;

/* em_x11_window_find only returns windows still marked in_use, and
 * XDestroyWindow clears that flag before the bridge call returns, so a
 * missing entry means the dialog is gone. */
static int window_is_gone(void* context) {
  WindowGoneContext* wait = context;
  return em_x11_window_find(wait->display, wait->window) == NULL;
}

/* Shared implementation. The extra service and budget let a caller that
 * owns an event dispatcher service up to that many queued events between
 * probes, so a nested loop stays responsive under a timer flood. The
 * host-facing entry passes no service, because the client loop owns
 * dispatch and a host stack must not steal its events. */
EmX11WaitStatus em_x11_wait_for_window(Window window,
                                       int timeout_ms,
                                       EmX11WaitService service,
                                       int event_budget) {
  WindowGoneContext context = {em_x11_get_display(), window};
  EmX11WaitSpec spec = {
    .probe = window_is_gone,
    .context = &context,
    .timeout_ms = timeout_ms,
    .after_yield = em_x11_deliver_pending_signals,
    .service = service,
    .event_budget = event_budget,
  };
  return em_x11_wait(&spec);
}

/* Returns 1 when the window is gone, 0 on timeout or when this build
 * cannot suspend (see wait_core.h). timeout_ms of 0 probes once. */
EMSCRIPTEN_KEEPALIVE
int em_x11_wait_for_window_gone(Window window, int timeout_ms) {
  return em_x11_wait_for_window(window, timeout_ms, NULL, 0) ==
             EM_X11_WAIT_READY
           ? 1
           : 0;
}
