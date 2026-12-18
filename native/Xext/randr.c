/*
 * Minimal RandR client surface. em-x11 is not a display server with modes,
 * so the extension exists for one purpose: tell a window manager that the
 * X screen changed size.
 *
 * twm never handles ConfigureNotify on the root window. It learns the
 * screen size from RRScreenChangeNotify and stores it in
 * ScreenInfo.MyDisplayWidth/Height, which its placement code reads. Without
 * this extension twm keeps placing windows inside the old bounds after the
 * host resizes the screen.
 *
 * Only the calls twm makes are implemented. XRRGetScreenInfo,
 * XRRSetScreenConfig and the output/crtc queries are not present; a client
 * that needs them has to grow this file rather than link a full libXrandr.
 */

#include "em_x11_internal.h"

#include <X11/Xlib.h>
#include <X11/extensions/Xrandr.h>
#include <emscripten.h>

/* Counts screen changes this client has applied. twm calls
 * XRRUpdateConfiguration from its RRScreenChangeNotify handler, so a
 * probe can assert that a host resize actually reached the window
 * manager instead of only reaching the X screen record. */
static unsigned int g_randr_screen_changes;

EMSCRIPTEN_KEEPALIVE
unsigned int em_x11_randr_screen_changes(void) {
  return g_randr_screen_changes;
}

Bool XRRQueryExtension(Display* dpy, int* event_base, int* error_base) {
  (void)dpy;
  if (event_base)
    *event_base = EM_X11_RANDR_EVENT_BASE;
  if (error_base)
    *error_base = EM_X11_RANDR_ERROR_BASE;
  return True;
}

/* Report 1.0. The extension surface here is the 1.0 screen-change subset
 * (select input + update configuration), so advertising 1.1 or 1.2 would
 * promise output and crtc queries this file does not answer. twm only
 * checks the extension presence and never calls this entry, so the lower
 * number costs nothing. */
Status XRRQueryVersion(Display* dpy, int* major, int* minor) {
  (void)dpy;
  if (major)
    *major = 1;
  if (minor)
    *minor = 0;
  return 1;
}

/* Subscribe the window to screen-change events. Only the root window can
 * carry the subscription in em-x11, because the screen is global. */
void XRRSelectInput(Display* dpy, Window window, int mask) {
  if (!dpy)
    return;
  if (window != dpy->screens[0].root)
    return;
  dpy->randr_root_mask = (unsigned long)mask;
}

/* Called by a client after it receives an RRScreenChangeNotifyEvent. Real
 * libXrandr uses the event to refresh its cached screen data. Here the
 * event carries the only copy, so copy it onto the Screen record. */
void XRRUpdateConfiguration(XEvent* event) {
  if (!event)
    return;
  XRRScreenChangeNotifyEvent* change = (XRRScreenChangeNotifyEvent*)event;
  if (change->type != EM_X11_RANDR_EVENT_BASE + RRScreenChangeNotify)
    return;
  Display* dpy = change->display;
  if (!dpy)
    return;
  Screen* screen = &dpy->screens[0];
  if (change->width > 0)
    screen->width = (unsigned int)change->width;
  if (change->height > 0)
    screen->height = (unsigned int)change->height;
  g_randr_screen_changes++;
}
