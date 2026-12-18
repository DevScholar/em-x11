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

/* Returns 1 when the window is gone, 0 on timeout or when this build
 * cannot suspend (see wait_core.h). timeout_ms of 0 probes once. */
EMSCRIPTEN_KEEPALIVE
int em_x11_wait_for_window_gone(Window window, int timeout_ms) {
  WindowGoneContext context = {em_x11_get_display(), window};
  EmX11WaitSpec spec = {window_is_gone, &context, timeout_ms,
                        em_x11_deliver_pending_signals};
  return em_x11_wait(&spec) == EM_X11_WAIT_READY ? 1 : 0;
}
