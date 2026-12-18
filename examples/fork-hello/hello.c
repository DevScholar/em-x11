/*
 * fork-hello -- the smallest em-x11 demo that runs through the fork pass.
 *
 * The window opens first, because the fork waits for a button press. The
 * button is an Xaw Command widget with its own action callback, and each
 * process runs its own copy of the toolkit loop until that callback fires. The
 * loop reaches XNextEvent and suspends through JSPI, so the kernel turn that
 * resumed the frame stays where it is until the press arrives. Both processes
 * keep separate copies of the widget tree, so the callback runs in the process
 * that dispatched the event and the exit codes stay apart.
 */

#include <X11/Intrinsic.h>
#include <X11/StringDefs.h>
#include <X11/Xaw/Command.h>
#include <stdio.h>
#include <string.h>

extern int em_x11_fork_demo(void);
extern int forkable_kernel_arena_bytes(void);
extern int forkable_kernel_arena_limit(void);

static XtAppContext demo_app;
static Widget demo_shell;
static Widget demo_button;
static GC demo_gc;
static int click_pending;
static int click_is_child;

static void handle_press(Widget widget, XtPointer client_data,
                         XtPointer call_data) {
  (void)widget;
  (void)client_data;
  click_pending = 1;

  (void)call_data;
  char text[64];
  snprintf(text, sizeof(text), "%s action", click_is_child ? "child" : "parent");
  XDrawString(XtDisplay(demo_shell), XtWindow(demo_shell), demo_gc, 24, 268, text,
              (int)strlen(text));
  XFlush(XtDisplay(demo_shell));
}

// Called from the frame function in the fork module. XtAppNextEvent runs the
// toolkit loop until the button callback fires, and the loop itself suspends
// the whole wasm stack through emscripten_sleep inside XNextEvent.
int em_x11_demo_wait_for_click(int is_child) {
  click_is_child = is_child;
  click_pending = 0;
  while (!click_pending) {
    XEvent event;
    XtAppNextEvent(demo_app, &event);
    XtDispatchEvent(&event);
  }
  click_pending = 0;
  return 1;
}

int main(int argc, char** argv) {
  demo_shell = XtAppInitialize(&demo_app, "ForkHello", NULL, 0, &argc, argv, NULL,
                               NULL, 0);
  if (!demo_shell) {
    fprintf(stderr, "fork-hello: XtAppInitialize failed\n");
    return 1;
  }

  XtVaSetValues(demo_shell, XtNwidth, 640, XtNheight, 400, XtNbackground,
                0x003020UL, NULL);
  demo_button = XtVaCreateManagedWidget(
      "press", commandWidgetClass, demo_shell, XtNlabel, "press me",
      XtNwidth, 560, XtNheight, 160, XtNborderWidth, 4, XtNbackground,
      0x1a4a3aUL, XtNforeground, 0xffffffUL, NULL);
  XtAddCallback(demo_button, XtNcallback, handle_press, NULL);
  XtRealizeWidget(demo_shell);

  demo_gc = XCreateGC(XtDisplay(demo_shell), XtWindow(demo_shell), 0, NULL);
  XSetForeground(XtDisplay(demo_shell), demo_gc, 0xFFFFFFUL);
  const char* prompt = "click the button once per process";
  XDrawString(XtDisplay(demo_shell), XtWindow(demo_shell), demo_gc, 24, 40, prompt,
              (int)strlen(prompt));
  XFlush(XtDisplay(demo_shell));

  int codes = em_x11_fork_demo();
  int parent = codes / 10000;
  int child = codes % 10000;
  printf("fork-hello: parent %d child %d\n", parent, child);

  // The largest break the client reached while it forked. It is the number that
  // decides whether the arena stride covers a toolkit client.
  int heap_peak = forkable_kernel_arena_bytes();
  int heap_limit = forkable_kernel_arena_limit();
  printf("fork-hello: heap peak %d limit %d\n", heap_peak, heap_limit);

  char title[64];
  snprintf(title, sizeof(title), "em-x11 fork %d/%d", parent, child);
  XStoreName(XtDisplay(demo_shell), XtWindow(demo_shell), title);

  char text[64];
  snprintf(text, sizeof(text), "parent exit %d   child exit %d", parent, child);
  XDrawString(XtDisplay(demo_shell), XtWindow(demo_shell), demo_gc, 24, 330, text,
              (int)strlen(text));

  char heap_text[64];
  snprintf(heap_text, sizeof(heap_text), "heap peak %d limit %d", heap_peak,
           heap_limit);
  XDrawString(XtDisplay(demo_shell), XtWindow(demo_shell), demo_gc, 24, 360,
              heap_text, (int)strlen(heap_text));
  XFlush(XtDisplay(demo_shell));
  return 0;
}
