/*
 * fork-hello -- the smallest em-x11 demo that runs through the fork pass.
 *
 * The fork itself happens before the window exists, because the two exit codes
 * are what the demo is about. The window then shows the pair, so a browser run
 * of the normal demo shows the fork result.
 */

#include <X11/Xlib.h>
#include <emscripten.h>
#include <stdio.h>
#include <string.h>

extern int em_x11_fork_demo(void);

int main(void) {
  int codes = em_x11_fork_demo();
  int parent = codes / 10000;
  int child = codes % 10000;
  printf("fork-hello: parent %d child %d\n", parent, child);

  Display* display = XOpenDisplay(NULL);
  if (!display) {
    fprintf(stderr, "fork-hello: XOpenDisplay failed\n");
    return 1;
  }

  Window root = XDefaultRootWindow(display);
  Window window = XCreateSimpleWindow(
    display, root, 80, 60, 400, 120, 0, BlackPixel(display, 0), 0x003020UL);
  char title[64];
  snprintf(title, sizeof(title), "em-x11 fork %d/%d", parent, child);
  XStoreName(display, window, title);
  XMapWindow(display, window);

  GC gc = XCreateGC(display, window, 0, NULL);
  XSetForeground(display, gc, 0xFFFFFFUL);
  char text[64];
  snprintf(text, sizeof(text), "parent exit %d   child exit %d", parent, child);
  XDrawString(display, window, gc, 24, 64, text, (int)strlen(text));
  XFlush(display);

  // Meanwhile the module also parks through JSPI. This function is not part of
  // the fork pass module, so it keeps one mechanism of its own, and the frame
  // the kernel copied has already returned by the time this suspends.
  emscripten_sleep(30);

  char after[64];
  snprintf(after, sizeof(after), "after jspi sleep");
  XDrawString(display, window, gc, 24, 88, after, (int)strlen(after));
  XFlush(display);
  return 0;
}
