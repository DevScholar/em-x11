/*
 * glx-gl4es -- smallest GLX client that proves the gl4es backend works.
 *
 * Flow: XOpenDisplay, glXChooseVisual, XCreateColormap, XCreateWindow,
 * glXCreateContext, glXMakeCurrent, then clear and draw one colour
 * triangle with immediate mode, glXSwapBuffers each frame.
 *
 * The window title carries the strings gl4es reports for GL_RENDERER and
 * GL_VERSION, so the browser page shows which layer answered.
 */

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <GL/gl.h>
#include <GL/glx.h>
#include <emscripten.h>
#include <stdio.h>
#include <string.h>

static Display* display;
static Window window;
static GLXContext gl_context;
static int width = 320;
static int height = 320;

static void report_gl_identity(void) {
  const char* renderer = (const char*)glGetString(GL_RENDERER);
  const char* version = (const char*)glGetString(GL_VERSION);
  const char* vendor = (const char*)glGetString(GL_VENDOR);
  printf("glx-gl4es: GL_VENDOR=%s\n", vendor ? vendor : "(null)");
  printf("glx-gl4es: GL_RENDERER=%s\n", renderer ? renderer : "(null)");
  printf("glx-gl4es: GL_VERSION=%s\n", version ? version : "(null)");

  char title[256];
  snprintf(title,
           sizeof(title),
           "glx-gl4es | %s | %s",
           renderer ? renderer : "no renderer",
           version ? version : "no version");
  XStoreName(display, window, title);
}

static void draw_frame(void) {
  glViewport(0, 0, width, height);
  glClearColor(0.09f, 0.13f, 0.22f, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

  glMatrixMode(GL_PROJECTION);
  glLoadIdentity();
  glMatrixMode(GL_MODELVIEW);
  glLoadIdentity();

  glBegin(GL_TRIANGLES);
  glColor3f(1.0f, 0.25f, 0.25f);
  glVertex2f(0.0f, 0.7f);
  glColor3f(0.25f, 1.0f, 0.35f);
  glVertex2f(-0.75f, -0.65f);
  glColor3f(0.3f, 0.45f, 1.0f);
  glVertex2f(0.75f, -0.65f);
  glEnd();

  glXSwapBuffers(display, window);
}

void tick(void) {
  while (XPending(display) > 0) {
    XEvent event;
    XNextEvent(display, &event);
    switch (event.type) {
      case Expose:
        if (event.xexpose.count == 0)
          draw_frame();
        break;
      case ConfigureNotify:
        width = event.xconfigure.width > 0 ? event.xconfigure.width : 1;
        height = event.xconfigure.height > 0 ? event.xconfigure.height : 1;
        break;
      case KeyPress:
        if (XLookupKeysym(&event.xkey, 0) == XK_Escape) {
          emscripten_cancel_main_loop();
          return;
        }
        break;
      default:
        break;
    }
  }
  draw_frame();
}

int main(void) {
  display = XOpenDisplay(NULL);
  if (!display) {
    fprintf(stderr, "glx-gl4es: XOpenDisplay failed\n");
    return 1;
  }

  int visual_attribs[] = {GLX_RGBA,
                          GLX_RED_SIZE,
                          8,
                          GLX_GREEN_SIZE,
                          8,
                          GLX_BLUE_SIZE,
                          8,
                          GLX_DEPTH_SIZE,
                          24,
                          GLX_DOUBLEBUFFER,
                          None};
  XVisualInfo* visual = glXChooseVisual(display, 0, visual_attribs);
  if (!visual) {
    fprintf(stderr, "glx-gl4es: glXChooseVisual failed\n");
    return 1;
  }

  Window root = XDefaultRootWindow(display);
  Colormap colormap =
    XCreateColormap(display, root, visual->visual, AllocNone);

  XSetWindowAttributes attributes;
  memset(&attributes, 0, sizeof(attributes));
  attributes.colormap = colormap;
  attributes.border_pixel = 0;
  attributes.event_mask =
    ExposureMask | StructureNotifyMask | KeyPressMask;

  window = XCreateWindow(display,
                         root,
                         40,
                         40,
                         width,
                         height,
                         0,
                         visual->depth,
                         InputOutput,
                         visual->visual,
                         CWBorderPixel | CWColormap | CWEventMask,
                         &attributes);
  XStoreName(display, window, "glx-gl4es");
  XMapWindow(display, window);

  gl_context = glXCreateContext(display, visual, NULL, True);
  if (!gl_context) {
    fprintf(stderr, "glx-gl4es: glXCreateContext failed\n");
    return 1;
  }
  if (!glXMakeCurrent(display, window, gl_context)) {
    fprintf(stderr, "glx-gl4es: glXMakeCurrent failed\n");
    return 1;
  }

  printf("glx-gl4es: glXIsDirect=%d\n", (int)glXIsDirect(display, gl_context));
  report_gl_identity();
  draw_frame();

  emscripten_set_main_loop(tick, 0, 1);
  return 0;
}
