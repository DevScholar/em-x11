/*
 * Test doubles for the dialog wait.
 *
 * dialog_wait.c reads the Display window table through
 * em_x11_window_find, so the probe supplies its own table with one
 * window it can open and close. Everything else in the probe links
 * against wait_core.c only.
 *
 * Not part of the library. Built by build.sh.
 */

#include "em_x11_internal.h"

#include <emscripten.h>
#include <string.h>

static Display g_probe_display;
static EmX11Window g_dialog_window;
static bool g_dialog_alive;

/* Stands in for dix/window.c. Same contract as the real one: a window
 * that XDestroyWindow has released is no longer found. */
EmX11Window* em_x11_window_find(Display* dpy, Window id) {
  (void)dpy;
  if (!g_dialog_alive || g_dialog_window.id != id)
    return NULL;
  return &g_dialog_window;
}

Display* em_x11_get_display(void) { return &g_probe_display; }

/* The real one lives in signal.c; the probe does not pull it in. */
void em_x11_deliver_pending_signals(void) {}

EMSCRIPTEN_KEEPALIVE
unsigned int probe_dialog_open(void) {
  memset(&g_dialog_window, 0, sizeof(g_dialog_window));
  g_dialog_window.in_use = true;
  g_dialog_window.id = 0x2A0001u;
  g_dialog_window.mapped = true;
  g_dialog_alive = true;
  return g_dialog_window.id;
}

EMSCRIPTEN_KEEPALIVE
void probe_dialog_close(void) { g_dialog_alive = false; }
