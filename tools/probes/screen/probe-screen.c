/*
 * Protocol probe for the dynamic screen size path.
 *
 * The page boots a Host, starts twm and then loads this module as a
 * second client. main() opens the display, subscribes to the root
 * events and a small window, then hands control back to JS through
 * emscripten_exit_with_live_runtime. The page drives the resize and
 * reads the results through the exported probe_screen_* entries.
 *
 * Asserted from JS:
 *   - root ConfigureNotify reaches this client after display.resize
 *   - the RandR screen change event reaches this client and twm
 *   - XQueryTree parent chain ends at the root, not at None
 *   - XTranslateCoordinates(win, root) equals the twm frame origin
 *     plus the client offset inside that frame
 *
 * Not part of the library. Built by tools/probes/screen/CMakeLists.txt.
 */

#include "em_x11_internal.h"

#include <X11/Xlib.h>
#include <X11/extensions/Xrandr.h>
#include <emscripten.h>
#include <stdbool.h>
#include <stddef.h>

#define PROBE_CHAIN_LIMIT 8

static Display* g_display;
static Window g_root;
static Window g_window;
static int g_randr_event_base;
static int g_randr_error_base;
static int g_randr_major;
static int g_randr_minor;
static int g_root_configure_count;
static int g_root_configure_width;
static int g_root_configure_height;
static int g_randr_event_count;
static int g_chain[PROBE_CHAIN_LIMIT];
static int g_chain_length;
static int g_translate_x;
static int g_translate_y;
static int g_local_x;
static int g_local_y;

EMSCRIPTEN_KEEPALIVE
int probe_screen_setup(void) {
  if (g_display)
    return 1;
  g_display = XOpenDisplay(NULL);
  if (!g_display)
    return 0;
  g_root = DefaultRootWindow(g_display);
  if (!XRRQueryExtension(g_display, &g_randr_event_base, &g_randr_error_base))
    return 0;
  if (!XRRQueryVersion(g_display, &g_randr_major, &g_randr_minor))
    return 0;
  XRRSelectInput(g_display, g_root, RRScreenChangeNotifyMask);
  XSelectInput(g_display, g_root, StructureNotifyMask);
  g_window = XCreateSimpleWindow(
    g_display, g_root, 60, 60, 360, 240, 0, 0, 0xFFFFFFUL);
  if (g_window == None)
    return 0;
  XStoreName(g_display, g_window, "screen-probe");
  XMapWindow(g_display, g_window);
  XFlush(g_display);
  return 1;
}

EMSCRIPTEN_KEEPALIVE
int probe_screen_pump(void) {
  if (!g_display)
    return 0;
  for (int guard = 0; guard < 256; guard++) {
    if (XPending(g_display) <= 0)
      break;
    XEvent event;
    XNextEvent(g_display, &event);
    if (event.type == ConfigureNotify && event.xconfigure.window == g_root) {
      g_root_configure_count++;
      g_root_configure_width = event.xconfigure.width;
      g_root_configure_height = event.xconfigure.height;
    } else if (event.type == g_randr_event_base + RRScreenChangeNotify) {
      g_randr_event_count++;
      /* twm calls this from its handler; doing the same here exercises
       * em_x11_randr_screen_changes instead of leaving it unreferenced. */
      XRRUpdateConfiguration(&event);
    }
  }
  return 1;
}

/* Walk win -> frame -> root with XQueryTree and report whether the
 * chain ends at the root. Returns the chain length, or a negative value
 * for a None parent / a cycle / running out of depth. */
EMSCRIPTEN_KEEPALIVE
int probe_screen_walk_parent_chain(void) {
  if (!g_display)
    return -3;
  g_chain_length = 0;
  Window current = g_window;
  for (int depth = 0; depth < PROBE_CHAIN_LIMIT; depth++) {
    Window root_return = None;
    Window parent_return = None;
    Window* children = NULL;
    unsigned int child_count = 0;
    if (!XQueryTree(
          g_display,
          current,
          &root_return,
          &parent_return,
          &children,
          &child_count))
      return -1;
    if (children)
      XFree(children);
    g_chain[g_chain_length++] = (int)current;
    if (current == g_root)
      return g_chain_length;
    if (parent_return == None || parent_return == current)
      return -1;
    current = parent_return;
  }
  return -2;
}

/* Fill the translate result plus the window's own position inside its
 * parent. The page compares the two against the Host tree: the frame
 * origin from getWindowAbsOrigin and the local offset from here. */
EMSCRIPTEN_KEEPALIVE
int probe_screen_translate(void) {
  if (!g_display || !g_window)
    return 0;
  int x = 0;
  int y = 0;
  if (!XTranslateCoordinates(
        g_display, g_window, g_root, 0, 0, &x, &y, NULL))
    return 0;
  g_translate_x = x;
  g_translate_y = y;
  XWindowAttributes attrs;
  if (XGetWindowAttributes(g_display, g_window, &attrs)) {
    g_local_x = attrs.x;
    g_local_y = attrs.y;
  }
  return 1;
}

EMSCRIPTEN_KEEPALIVE
int probe_screen_randr_changes(void) {
  return (int)em_x11_randr_screen_changes();
}

EMSCRIPTEN_KEEPALIVE
int probe_screen_randr_major(void) {
  return g_randr_major;
}

EMSCRIPTEN_KEEPALIVE
int probe_screen_randr_minor(void) {
  return g_randr_minor;
}

EMSCRIPTEN_KEEPALIVE
int probe_screen_root_configure_count(void) {
  return g_root_configure_count;
}

EMSCRIPTEN_KEEPALIVE
int probe_screen_root_configure_width(void) {
  return g_root_configure_width;
}

EMSCRIPTEN_KEEPALIVE
int probe_screen_root_configure_height(void) {
  return g_root_configure_height;
}

EMSCRIPTEN_KEEPALIVE
int probe_screen_randr_event_count(void) {
  return g_randr_event_count;
}

EMSCRIPTEN_KEEPALIVE
int probe_screen_chain_length(void) {
  return g_chain_length;
}

EMSCRIPTEN_KEEPALIVE
int probe_screen_chain_at(int index) {
  if (index < 0 || index >= g_chain_length)
    return 0;
  return g_chain[index];
}

EMSCRIPTEN_KEEPALIVE
int probe_screen_window_id(void) {
  return (int)g_window;
}

EMSCRIPTEN_KEEPALIVE
int probe_screen_root_id(void) {
  return (int)g_root;
}

EMSCRIPTEN_KEEPALIVE
int probe_screen_translate_x(void) {
  return g_translate_x;
}

EMSCRIPTEN_KEEPALIVE
int probe_screen_translate_y(void) {
  return g_translate_y;
}

EMSCRIPTEN_KEEPALIVE
int probe_screen_local_x(void) {
  return g_local_x;
}

EMSCRIPTEN_KEEPALIVE
int probe_screen_local_y(void) {
  return g_local_y;
}

EMSCRIPTEN_KEEPALIVE
int probe_screen_screen_width(void) {
  return g_display ? (int)g_display->screens[0].width : 0;
}

EMSCRIPTEN_KEEPALIVE
int probe_screen_screen_height(void) {
  return g_display ? (int)g_display->screens[0].height : 0;
}

int main(void) {
  /* Keep the module alive after setup: a normal return would run the
   * exit path and close the X connection the page still needs. */
  probe_screen_setup();
  emscripten_exit_with_live_runtime();
  return 0;
}
