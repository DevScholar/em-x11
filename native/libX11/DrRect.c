/*
 * XDrawRectangle — outline a rectangle.
 * Upstream: libX11/src/DrRect.c
 */

#include "em_x11_internal.h"

int XDrawRectangle(Display* display,
                   Drawable d,
                   GC gc,
                   int x,
                   int y,
                   unsigned int width,
                   unsigned int height) {
  (void)display;
  if (!gc || gc_line_disabled(gc))
    return 0;
  int x2 = x + (int)width;
  int y2 = y + (int)height;
  if (gc->function == GXxor) {
    /* One request, one touched map on the host, so the four corners are
     * inverted once instead of being toggled twice by two edges. */
    em_x11_js_draw_xor_rect((Window)d,
                            x,
                            y,
                            x2,
                            y2,
                            gc->foreground,
                            gc->line_width,
                            gc->subwindow_mode);
    return 1;
  }
  em_x11_js_draw_line((Window)d,
                      x,
                      y,
                      x2,
                      y,
                      gc->foreground,
                      gc->line_width,
                      gc->function,
                      gc->subwindow_mode);
  em_x11_js_draw_line((Window)d,
                      x2,
                      y,
                      x2,
                      y2,
                      gc->foreground,
                      gc->line_width,
                      gc->function,
                      gc->subwindow_mode);
  em_x11_js_draw_line((Window)d,
                      x2,
                      y2,
                      x,
                      y2,
                      gc->foreground,
                      gc->line_width,
                      gc->function,
                      gc->subwindow_mode);
  em_x11_js_draw_line((Window)d,
                      x,
                      y2,
                      x,
                      y,
                      gc->foreground,
                      gc->line_width,
                      gc->function,
                      gc->subwindow_mode);
  return 1;
}
