/*
 * em-x11 GLX backend over gl4es.
 *
 * gl4es translates OpenGL 1.x/2.x calls into GLES2 calls. Built with
 * NOX11 and NOEGL it owns no window system and loads no driver: the
 * embedding program creates the GL ES context and hands gl4es the
 * function lookup plus the main framebuffer size. This file is that
 * embedding program for em-x11.
 *
 * Per-context model
 *   - Each GLXContext owns an OffscreenCanvas (em_x11_js_glx_create_context)
 *     and the Emscripten WebGL2 context created against it.
 *   - glXMakeCurrent binds that WebGL2 context and, on the first call,
 *     initialises gl4es. gl4es then resolves every GLES2 entry point
 *     through emscripten_GetProcAddress, which is emscripten's own
 *     GLES2/WebGL2 binding table.
 *   - glXSwapBuffers flushes the gl4es command stream, blits the canvas
 *     into the X window backing surface and yields once.
 *
 * gl4es keeps one global GL state, so this backend supports one current
 * context at a time. Contexts beyond the first are accepted but share the
 * gl4es state.
 *
 * Pixmaps, pbuffers, indirect rendering and glXCreateContextAttribsARB
 * are not implemented. Visual and FBConfig queries are canned, matching
 * the WebGL2 context em-x11 creates.
 */

#include "em_x11_internal.h"

/* Resolves to the gl4es header, whose prototypes are the entry points
 * this backend links against. */
#include <GL/gl.h>
#include <GL/glx.h>

#include <gl4esinit.h>

#include <emscripten.h>
#include <emscripten/html5.h>
#include <emscripten/html5_webgl.h>

#include <stdlib.h>
#include <string.h>

/* Bridges in em_x11/bridges.c. */
extern int em_x11_js_glx_create_context(int width,
                                        int height,
                                        int outTargetIdPtr,
                                        int outTargetIdLen);
extern void em_x11_js_glx_destroy_context(int id);
extern void em_x11_js_glx_swap_buffers(int id, unsigned int drawable);
extern void em_x11_js_glx_resize(int id, int width, int height);

/* gl4es exports these only in the NOX11 + NOEGL build (src/gl/gl4es.c). */
extern void gl4es_pre_swap(void);

#define EM_X11_GLX4ES_DEFAULT_W 300
#define EM_X11_GLX4ES_DEFAULT_H 300

struct __GLXcontextRec {
  Display* dpy;
  XVisualInfo vis;
  Bool direct;
  int js_id;          /* GlxManager-side id; 0 means not realised. */
  char target_id[32]; /* "!em-x11-glx-N" in Module.specialHTMLTargets. */
  EMSCRIPTEN_WEBGL_CONTEXT_HANDLE webgl;
  int width;
  int height;
  GLXDrawable drawable;
};

struct __GLXFBConfigRec {
  int placeholder;
};

/* --- gl4es bootstrap ----------------------------------------------------- */

static Bool g_gl4es_ready = False;
static GLXContext g_current_ctx = NULL;
static GLXDrawable g_current_drawable = 0;
static Display* g_current_display = NULL;

/* gl4es asks for the default framebuffer size whenever it needs to know
 * the window geometry. Answer with the size of the context being drawn. */
static void em_x11_glx4es_get_main_fb_size(int* width, int* height) {
  GLXContext ctx = g_current_ctx;
  if (width)
    *width = ctx && ctx->width > 0 ? ctx->width : 1;
  if (height)
    *height = ctx && ctx->height > 0 ? ctx->height : 1;
}

static void em_x11_glx4es_init_once(void) {
  if (g_gl4es_ready)
    return;
  set_getmainfbsize(em_x11_glx4es_get_main_fb_size);
  initialize_gl4es();
  g_gl4es_ready = True;
}

/* --- query / version ----------------------------------------------------- */

Bool glXQueryExtension(Display* dpy, int* errorBase, int* eventBase) {
  (void)dpy;
  if (errorBase)
    *errorBase = 128;
  if (eventBase)
    *eventBase = 64;
  return True;
}

Bool glXQueryVersion(Display* dpy, int* major, int* minor) {
  (void)dpy;
  if (major)
    *major = 1;
  if (minor)
    *minor = 4;
  return True;
}

const char* glXQueryExtensionsString(Display* dpy, int screen) {
  (void)dpy;
  (void)screen;
  return "";
}

const char* glXQueryServerString(Display* dpy, int screen, int name) {
  (void)dpy;
  (void)screen;
  switch (name) {
    case GLX_VENDOR:
      return "em-x11 gl4es";
    case GLX_VERSION:
      return "1.4";
    case GLX_EXTENSIONS:
      return "";
    default:
      return "";
  }
}

const char* glXGetClientString(Display* dpy, int name) {
  return glXQueryServerString(dpy, 0, name);
}

/* --- visual / fbconfig --------------------------------------------------- */

static void em_x11_glx4es_fill_visual(Display* dpy, XVisualInfo* out) {
  memset(out, 0, sizeof(*out));
  out->visual = dpy ? &dpy->visual0 : NULL;
  out->visualid = dpy ? dpy->visual0.visualid : 1;
  out->screen = 0;
  out->depth = 24;
  out->class = TrueColor;
  out->red_mask = 0x00FF0000;
  out->green_mask = 0x0000FF00;
  out->blue_mask = 0x000000FF;
  out->colormap_size = 256;
  out->bits_per_rgb = 8;
}

XVisualInfo* glXChooseVisual(Display* dpy, int screen, int* attribList) {
  (void)screen;
  (void)attribList;
  XVisualInfo* vi = (XVisualInfo*)malloc(sizeof(*vi));
  if (!vi)
    return NULL;
  em_x11_glx4es_fill_visual(dpy, vi);
  return vi;
}

int glXGetConfig(Display* dpy, XVisualInfo* vis, int attrib, int* value) {
  (void)dpy;
  (void)vis;
  if (!value)
    return GLX_BAD_VALUE;
  switch (attrib) {
    case GLX_USE_GL:
    case GLX_RGBA:
    case GLX_DOUBLEBUFFER:
      *value = 1;
      break;
    case GLX_RED_SIZE:
    case GLX_GREEN_SIZE:
    case GLX_BLUE_SIZE:
    case GLX_ALPHA_SIZE:
      *value = 8;
      break;
    case GLX_DEPTH_SIZE:
      *value = 24;
      break;
    case GLX_STENCIL_SIZE:
      *value = 8;
      break;
    case GLX_BUFFER_SIZE:
      *value = 32;
      break;
    case GLX_LEVEL:
    case GLX_STEREO:
    case GLX_AUX_BUFFERS:
      *value = 0;
      break;
    default:
      *value = 0;
      return GLX_BAD_ATTRIBUTE;
  }
  return 0;
}

GLXFBConfig* glXChooseFBConfig(Display* dpy,
                               int screen,
                               const int* attribList,
                               int* nitems) {
  (void)dpy;
  (void)screen;
  (void)attribList;
  static struct __GLXFBConfigRec one = {0};
  GLXFBConfig* arr = (GLXFBConfig*)malloc(sizeof(GLXFBConfig));
  if (!arr) {
    if (nitems)
      *nitems = 0;
    return NULL;
  }
  arr[0] = &one;
  if (nitems)
    *nitems = 1;
  return arr;
}

XVisualInfo* glXGetVisualFromFBConfig(Display* dpy, GLXFBConfig config) {
  (void)config;
  return glXChooseVisual(dpy, 0, NULL);
}

int glXGetFBConfigAttrib(Display* dpy,
                         GLXFBConfig config,
                         int attribute,
                         int* value) {
  (void)config;
  return glXGetConfig(dpy, NULL, attribute, value);
}

/* --- context lifecycle --------------------------------------------------- */

static Bool em_x11_glx4es_realize(GLXContext ctx) {
  if (ctx->webgl)
    return True;

  int js_id = em_x11_js_glx_create_context(ctx->width,
                                           ctx->height,
                                           (int)(uintptr_t)ctx->target_id,
                                           (int)sizeof(ctx->target_id));
  if (js_id <= 0)
    return False;
  ctx->js_id = js_id;

  EmscriptenWebGLContextAttributes attrs;
  emscripten_webgl_init_context_attributes(&attrs);
  attrs.alpha = false;
  attrs.depth = true;
  attrs.stencil = true;
  attrs.antialias = true;
  attrs.premultipliedAlpha = false;
  attrs.preserveDrawingBuffer = false;
  /* gl4es needs GLES2, which WebGL2 provides as a superset. A WebGL1
   * context would also work for GLES2 calls, but WebGL2 is the target
   * of this phase. */
  attrs.majorVersion = 2;
  attrs.minorVersion = 0;
  attrs.enableExtensionsByDefault = true;

  ctx->webgl = emscripten_webgl_create_context(ctx->target_id, &attrs);
  if (!ctx->webgl) {
    em_x11_js_glx_destroy_context(ctx->js_id);
    ctx->js_id = 0;
    return False;
  }
  return True;
}

GLXContext glXCreateContext(Display* dpy,
                            XVisualInfo* vis,
                            GLXContext shareList,
                            Bool direct) {
  (void)shareList;
  GLXContext ctx = (GLXContext)calloc(1, sizeof(*ctx));
  if (!ctx)
    return NULL;
  ctx->dpy = dpy;
  if (vis)
    ctx->vis = *vis;
  ctx->direct = direct;
  ctx->width = EM_X11_GLX4ES_DEFAULT_W;
  ctx->height = EM_X11_GLX4ES_DEFAULT_H;
  return ctx;
}

void glXDestroyContext(Display* dpy, GLXContext ctx) {
  (void)dpy;
  if (!ctx)
    return;
  if (ctx->webgl)
    emscripten_webgl_destroy_context(ctx->webgl);
  if (ctx->js_id)
    em_x11_js_glx_destroy_context(ctx->js_id);
  if (ctx == g_current_ctx) {
    g_current_ctx = NULL;
    g_current_drawable = 0;
    g_current_display = NULL;
  }
  free(ctx);
}

static void
em_x11_glx4es_match_drawable(GLXContext ctx,
                             Display* dpy,
                             GLXDrawable drawable) {
  if (!dpy || !drawable)
    return;
  XWindowAttributes wa;
  if (XGetWindowAttributes(dpy, (Window)drawable, &wa) == 0)
    return;
  int w = wa.width > 0 ? wa.width : 1;
  int h = wa.height > 0 ? wa.height : 1;
  if (w == ctx->width && h == ctx->height)
    return;
  ctx->width = w;
  ctx->height = h;
  if (ctx->js_id)
    em_x11_js_glx_resize(ctx->js_id, w, h);
}

Bool glXMakeCurrent(Display* dpy, GLXDrawable drawable, GLXContext ctx) {
  if (!ctx) {
    emscripten_webgl_make_context_current(0);
    g_current_display = dpy;
    g_current_drawable = 0;
    g_current_ctx = NULL;
    return True;
  }
  if (drawable) {
    ctx->drawable = drawable;
    em_x11_glx4es_match_drawable(ctx, dpy, drawable);
  }
  if (!em_x11_glx4es_realize(ctx))
    return False;
  if (emscripten_webgl_make_context_current(ctx->webgl) !=
      EMSCRIPTEN_RESULT_SUCCESS)
    return False;
  g_current_display = dpy;
  g_current_drawable = drawable;
  g_current_ctx = ctx;
  /* gl4es probes the driver through the now-bound GLctx, so it must run
   * after make_context_current and after the size callback can answer. */
  em_x11_glx4es_init_once();
  return True;
}

Bool glXMakeContextCurrent(Display* dpy,
                           GLXDrawable draw,
                           GLXDrawable read,
                           GLXContext ctx) {
  (void)read;
  return glXMakeCurrent(dpy, draw, ctx);
}

GLXContext glXGetCurrentContext(void) { return g_current_ctx; }
GLXDrawable glXGetCurrentDrawable(void) { return g_current_drawable; }
Display* glXGetCurrentDisplay(void) { return g_current_display; }

Bool glXIsDirect(Display* dpy, GLXContext ctx) {
  (void)dpy;
  return ctx ? ctx->direct : False;
}

/* --- frame presentation -------------------------------------------------- */

void glXSwapBuffers(Display* dpy, GLXDrawable drawable) {
  (void)dpy;
  GLXContext ctx = g_current_ctx;
  if (!ctx || !ctx->js_id)
    return;
  em_x11_glx4es_match_drawable(ctx, ctx->dpy ? ctx->dpy : dpy, drawable);
  /* Closes an open glBegin block, flushes recorded lists and blits the
   * gl4es main FBO when one is in use. */
  gl4es_pre_swap();
  glFlush();
  em_x11_js_glx_swap_buffers(ctx->js_id, (unsigned int)drawable);
  /* Let the browser compositor run before the next frame; JSPI
   * suspends and resumes this call on the next microtask. */
  emscripten_sleep(0);
}

void glXWaitGL(void) {}
void glXWaitX(void) {}

/* --- extension dispatch -------------------------------------------------- */

void (*glXGetProcAddress(const GLubyte* procName))(void) {
  if (!procName)
    return NULL;
  return (void (*)(void))gl4es_GetProcAddress((const char*)procName);
}

void (*glXGetProcAddressARB(const GLubyte* procName))(void) {
  return glXGetProcAddress(procName);
}
