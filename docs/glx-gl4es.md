# GLX over gl4es

Phase 1 feasibility of a gl4es-backed GLX. The backend lives in
`native/glx/glx_gl4es.c` and builds as `libGLX4ES.a`, a separate archive
from `libGLX.a` so a demo opts in by linking it first. `examples/glx-gl4es`
is the client that exercises it.

## Pin and license

- Upstream `https://github.com/ptitSeb/gl4es`
- Pin `17f0894e19d1553e4176276c759915dab44c08e2`, the commit the
  libx11-compat reference build uses in `mk/gl4es.mk`. Upstream master was
  66 commits ahead on 2026-12-13.
- MIT. `LICENSE` ships inside the fetched tree; the source itself is not
  committed and stays under `ignored-area/third-party/gl4es`.
- Fetched by `scripts/fetch-third-party.sh` through the `github` layout,
  which reads `gl4es-17f0894e.tar.gz` from `ignored-area/tarballs` or
  downloads `https://codeload.github.com/ptitSeb/gl4es/tar.gz/17f0894e`.

## What gl4es needs from Emscripten

gl4es is built with `NOX11`, `NOEGL`, `NO_LOADER`, `NO_INIT_CONSTRUCTOR`,
`NO_GBM`, `DEFAULT_ES=2` and `STATICLIB`. In that shape it owns no window
system and loads no driver. The embedder has to do three things, all of
which the GLX backend does.

1. Create the GL context. `glXMakeCurrent` creates an OffscreenCanvas
   through `em_x11_js_glx_create_context` and an Emscripten WebGL2 context
   on it with `emscripten_webgl_create_context`.
2. Supply the main framebuffer size. `set_getmainfbsize` installs a
   callback that answers with the current drawable geometry.
3. Initialise once. The first `glXMakeCurrent` calls `initialize_gl4es`,
   after the WebGL context is current so gl4es can probe it.

Every GLES2 entry point is resolved through `emscripten_GetProcAddress`.
That requires `-s FULL_ES2=1`. Without it Emscripten exports a smaller
binding table and gl4es's VBO path calls `glVertexAttribPointer` with no
array buffer bound, which WebGL rejects with `INVALID_OPERATION` and the
frame stays black. This was measured, not assumed.

No EGL shim is needed. gl4es never asks for `eglCreateContext`,
`eglMakeCurrent` or `eglSwapBuffers` in this configuration. The pieces
that would otherwise sit in EGL are the three steps above, expressed
against `emscripten_webgl_*` instead.

## Build parameters

`cmake/third-party/gl4es/CMakeLists.txt` compiles `src/gl/*.c`,
`src/gl/math/*.c`, `src/gl/wrap/*.c` and `src/glx/hardext.c` into
`libGL4ES.a` with `-O3` (the release default), `-w` and
`-fvisibility=hidden`. The upstream CMakeLists is not used because it
targets shared libraries and EGL/GBM probes that a static wasm archive
cannot use.

`examples/glx-gl4es` links `libGL4ES.a` then `libGLX4ES.a` ahead of the
port archives and adds `-s FULL_ES2=1 -s MIN_WEBGL_VERSION=2
-s MAX_WEBGL_VERSION=2`. JSPI and the rest of the demo flags come from
`em_x11_finalize_demo`.

## Sizes

| Artifact | Bytes |
| --- | --- |
| `libGL4ES.a` | 1943462 |
| `libGLX4ES.a` | 5072 |
| `glx-gl4es.wasm` | 506930 |
| `glx-gl4es.js` | 244112 |
| `glxgears-gl4es.wasm` | 1082910 |
| `glxgears-gl4es.js` | 239655 |
| `hello.wasm`, X11 only, for comparison | 48877 |

gl4es and the GLES2 binding table add roughly 457 KiB of wasm over an
Xlib-only demo. glxgears reaches more of gl4es, so the linker keeps more
of it and the binary grows to 1.03 MiB. Half of the archive is unused
code that the linker drops; the number to watch is the linked wasm.

## Test result

Built with `-DEM_X11_BUILD_THIRD_PARTY=OFF` on
`integration/final-fixes` `9e9badc2`, served as a static page and loaded
in Chrome 157 headless with SwiftShader.

Both demos declare `LIBS X11 Xext`. The demo helper exports
`em_x11_randr_screen_changes`, which lives in `libXext.a`, so the archive
has to be built and linked even though neither client calls randr itself.

Console output proves gl4es is the layer that answered.

```
LIBGL: Initialising gl4es
LIBGL: v1.1.7 built on Dec 17 2026
LIBGL: Using GLES 2.0 backend
LIBGL: Targeting OpenGL 2.1
glx-gl4es: glXIsDirect=1
glx-gl4es: GL_VENDOR=GL4ES wrapping an unknown hardware
glx-gl4es: GL_RENDERER=GL4ES using an unknown renderer
glx-gl4es: GL_VERSION=2.1 gl4es wrapper 1.1.7
```

The screenshot of the page shows one 320x320 X window with a colour
triangle and the clear colour behind it. Sampled pixels are background
`(23, 33, 56)`, which matches `glClearColor(0.09, 0.13, 0.22, 1.0)`, and
triangle corners `(202, 99, 95)`, `(68, 241, 102)` and `(78, 124, 240)`,
which match the three `glColor3f` values. The call chain under test is
`glXChooseVisual`, `glXCreateContext`, `glXMakeCurrent`, `glClear`,
`glBegin`/`glEnd`, `glXSwapBuffers`.

### glxgears as the second client

`examples/glxgears-gl4es` compiles the upstream mesa-demos `glxgears.c`
unchanged against `libGL4ES.a` and `libGLX4ES.a`. It is the same source as
`examples/glxgears`, but with no `LEGACY_GL_EMULATION`, no display-list
shim and no `--wrap` flags, because gl4es implements `glNewList`,
`glCallList` and the rest itself.

Three consecutive five second windows in one run reported 217.6, 168.4
and 177.2 FPS. A second run that kept the triangle page open in another
tab reported 194.0, 159.6 and 146.1 FPS, with no WebGL
`INVALID_OPERATION` warning and no page error in either tab. Both
binaries link the same `libGLX4ES.a`, so the archive serves two
independent clients and two independent wasm instances.

Two failure points show up in this client.

- `glxgears -swapinterval` asks for `glXSwapIntervalEXT` through
  `glXGetProcAddressARB`. The backend resolves GL names through
  `gl4es_GetProcAddress` and returns NULL for GLX extension names, so that
  option would dereference a null pointer. It is unused by default.
- The window keeps the 300x300 default geometry. There is no window
  manager in the host to resize it, and the backend has no swap-interval
  control, so frame pacing comes from the browser compositor rather than
  vsync.

## Display list VBO defect

`glxgears` drew the correct gear outlines but lost their front faces when
run through gl4es. The first suspect was the way gl4es maps
`GL_QUAD_STRIP` onto `GL_TRIANGLE_STRIP` (`src/gl/drawing.c` line 320 and
the render list paths in `src/gl/list.c`). A minimum repro with the same
quad strip and the same quads, unlit and lit, with culling on and off,
covered 32000 pixels in all four panels, so the mapping keeps geometry and
winding intact.

The numbers below compare static frames of the same client. The reference
is the same `glxgears.c` linked against `LEGACY_GL_EMULATION`, which has no
gl4es in the path. Lit pixels are pixels inside the 300x300 client window
that are not the black clear colour, and IoU is against the reference.

| Variant | Lit pixels | IoU |
| --- | --- | --- |
| reference, legacy GL | 26002 | 1.000 |
| gl4es, display lists, before the patch | 21787 | 0.838 |
| gl4es, display lists, after the patch | 26002 | 1.000 |
| gl4es, `GL_CULL_FACE` off | 25021 | 0.962 |
| gl4es, `GL_DEPTH_TEST` off | 21786 | 0.838 |
| gl4es, `glFrontFace(GL_CW)` | 21478 | 0.826 |
| gl4es, no `glNormal3f` | 21968 | 0.838 |
| gl4es, `glCallList` replaced by direct `gear()` calls | 26002 | 1.000 |
| gl4es, `LIBGL_USEVBO=0` | 26002 | 1.000 |

Depth is not involved, because disabling it changes nothing. Culling is
involved but not inverted, because flipping the front face makes the frame
worse and an explicit `glFrontFace(GL_CCW)` matches the default exactly.
Removing the normals changes nothing, so the lighting split around
`glNormal3f` calls is not it either. Drawing the same geometry immediately
instead of from a compiled list matches the reference pixel for pixel.

## Root cause

The faces were lost in the index path of the display list replay, not in
index generation, batching or attribute copies. The generated indices are
correct and the element buffer holds the right data at draw time. A probe
on `WebGL2RenderingContext` confirmed the binding and the buffer size while
the frame stayed empty.

The loss comes from the contract between gl4es and Emscripten's `FULL_ES2`
client array emulation. A compiled list keeps its vertex arrays in client
memory, and the replay hands them to `glVertexPointer` (`src/gl/listdraw.c`
line 534), so Emscripten shadows them. Emscripten uploads the shadowed
arrays inside `glDrawElements`, and it takes the vertex count from the
client index array (`src/lib/libwebgl.js`, `glDrawElements`, the `vertexes`
loop). When an element buffer is bound it skips that computation, keeps
`vertexes` at zero and calls `preDrawHandleClientVertexAttribBindings(0)`,
which uploads no data and points every shadowed attribute at a one byte
temporary buffer. All attributes then read `(0, 0, 0, 0)` and the triangles
collapse.

The same list works when the indices stay in client memory, because
Emscripten then derives the vertex range from them. It also works when the
vertices come from a buffer, because no client array is shadowed. Only the
combination of a client vertex array and an index buffer breaks, and the
display list replay is the one place that produces it.

## Patch

`patches/gl4es/0001-keep-display-list-indices-in-client-memory.patch`
keeps `use_vbo_indices` at one while `list->vbo_array` is zero, so the
replay passes the client index pointer when the vertex arrays are still in
client memory. A list that owns a vertex array buffer keeps using an index
buffer. `scripts/fetch-third-party.sh` applies `patches/<name>/*.patch`
with `git apply -p1` after extraction.

With the patch `glxgears` reports 220.4, 182.6 and 178.9 FPS over three
five second windows, against 216.4, 174.1 and 172.5 with `LIBGL_USEVBO=0`
on the same machine, so the fix costs nothing in frame rate. The first
window also matches the 215.4 FPS measured before the workaround. The
triangle demo keeps its colours and the `glGetString` output is unchanged.

## Limits

- gl4es keeps one global GL state. Two contexts can exist but share it;
  `glXMakeCurrent` switching between them does not save and restore state.
- No `glXCreateContextAttribsARB`, pbuffers, GLX pixmaps or indirect
  rendering. Visual and FBConfig queries stay canned.
- `glXSwapBuffers` blits the OffscreenCanvas into the X window backing
  surface and yields once, the same path `libGLX.a` uses.
- The full third-party build was not run in this round. The `emconfigure`
  probes take minutes per package in this sandbox, so the demos were built
  with `EM_X11_BUILD_THIRD_PARTY=OFF`. `glxgears` links gl4es cleanly from
  the staged mesa-demos source; the Xt, Xaw and twm demos remain
  unverified.

## Next steps

- Compare `glxgears` frame counts with the `LEGACY_GL_EMULATION` build
  once the full third-party build runs.
- Implement `glXSwapIntervalEXT` and `glXSwapIntervalMESA` so clients that
  gate on them stop getting NULL.
- Per-context state save and restore, or one WebGL context per GLXContext
  with gl4es state replayed on switch.
- `glXCreateContextAttribsARB` for clients that ask for a core profile.
- Texture, shader and display-list coverage beyond immediate mode.
- The patch keeps display list indices in client memory whenever the list
  vertices are client side. Moving the list vertices into a buffer and
  realising the attribute pointers from it would let both sides stay on
  the VBO path, and needs the replay to stop going through Emscripten's
  client array shadowing.
