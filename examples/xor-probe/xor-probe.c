/*
 * xor-probe -- pixel-level GXxor rectangle probe.
 *
 * The probe draws a rectangle on the root window with a GXxor GC and
 * IncludeInferiors, erases it by drawing the same rectangle again, then
 * draws it once more and exits without erasing. The browser test reads
 * canvas pixels after each phase and checks
 *
 *   - every outline pixel is the channel-wise inverse of the pixel below
 *   - the four corners are inverted once, not cancelled by two edges
 *   - the second draw restores the canvas byte for byte
 *   - the exit path drops the still-visible overlay
 *
 * The child window under the top edge proves IncludeInferiors reaches
 * through child windows. The rectangle is at (120,130)-(220,170), and the
 * child sits at (150,125)-(190,145), so the top edge crosses it.
 */

#include <X11/Xlib.h>
#include <emscripten.h>
#include <stdio.h>

#define RECT_X 120
#define RECT_Y 130
#define RECT_W 100
#define RECT_H 40
#define CHILD_X 150
#define CHILD_Y 125
#define CHILD_W 40
#define CHILD_H 20

static Display* display;
static Window root;
static Window child;
static GC gc;
static int phase;
static double phase_started;

static void draw_probe_rect(void) {
  XDrawRectangle(display, root, gc, RECT_X, RECT_Y, RECT_W, RECT_H);
  XFlush(display);
}

static void tick(void) {
  double now = emscripten_get_now();
  switch (phase) {
    case 0:
      if (now - phase_started < 2000.0)
        return;
      draw_probe_rect();
      printf("xor-probe: rectangle drawn\n");
      phase = 1;
      phase_started = now;
      break;

    case 1:
      if (now - phase_started < 3000.0)
        return;
      draw_probe_rect();
      printf("xor-probe: rectangle erased\n");
      phase = 2;
      phase_started = now;
      break;

    case 2:
      if (now - phase_started < 3000.0)
        return;
      XDestroyWindow(display, child);
      XFlush(display);
      printf("xor-probe: child window destroyed\n");
      phase = 3;
      phase_started = now;
      break;

    case 3:
      if (now - phase_started < 1000.0)
        return;
      draw_probe_rect();
      printf("xor-probe: overlay left live before exit\n");
      phase = 4;
      phase_started = now;
      break;

    case 4:
      if (now - phase_started < 1000.0)
        return;
      printf("xor-probe: forcing exit\n");
      fflush(stdout);
      /* Skip normal main-loop unwinding: force_exit goes through
       * _proc_exit even with an event loop installed, so Module.onExit
       * tears the connection down like a real client exit. */
      emscripten_force_exit(0);
      break;

    default:
      break;
  }
}

int main(void) {
  display = XOpenDisplay(NULL);
  if (!display) {
    fprintf(stderr, "xor-probe: XOpenDisplay failed\n");
    return 1;
  }

  root = DefaultRootWindow(display);
  gc = XCreateGC(display, root, 0, NULL);
  XSetFunction(display, gc, GXxor);
  XSetSubwindowMode(display, gc, IncludeInferiors);
  XSetForeground(display, gc, 0xFFFFFFUL);

  child = XCreateSimpleWindow(
    display, root, CHILD_X, CHILD_Y, CHILD_W, CHILD_H, 0, 0, 0x808080UL);
  XMapWindow(display, child);
  XFlush(display);

  phase = 0;
  phase_started = emscripten_get_now();
  emscripten_set_main_loop(tick, 0, 1);
  return 0;
}
