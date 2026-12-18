/**
 * Host facade: the single object every wasm client (and every demo
 * harness) talks to. Implements the EmX11Host interface used by the
 * EM_JS bridges in native/em_x11/bridges.c, plus the launchClient
 * coordination that dev demos use to start each wasm.
 *
 * Internally Host is a thin coordinator over a set of manager classes,
 * one per concern. The split mirrors xserver's dix/ subdirectory layout:
 *
 *   atom.ts        -- xserver/dix/atom.c (XInternAtom, XGetAtomName)
 *   property.ts    -- xserver/dix/property.c (Change/Get/Delete/List)
 *   window.ts      -- xserver/dix/window.c (Create/Map/Destroy/Reparent)
 *   events.ts      -- xserver/dix/events.c (XSelectInput, redirect, Expose)
 *   connection.ts  -- per-client state + XID range allocation
 *   devices.ts     -- xserver/dix/devices.c (mouse + keyboard delivery)
 *   gc.ts          -- xserver/dix/gc.c (drawing) + dix/pixmap.c (lifecycle)
 *   render/        -- xserver/mi/ software renderer (window tree, paint)
 *
 * No real X server is implemented here -- we shim only enough server
 * semantics that Tk / Xt / twm linking against real Xlib think they
 * have one. See src/host/README in xserver-counterpart comments for
 * what each method's authoritative source-of-truth is.
 *
 * Host installs itself under Module?.['emX11Host'] via attachToBridge()
 * so the C-side bridges (native/em_x11/bridges.c EM_JS bodies, or
 * native/src/lib/library_em-x11.js in the static-link path) can reach
 * it synchronously.  Internal caches / debug flags go under
 * Module?.['emX11Caches'] / Module?.['emX11Debug'].  Public-facing
 * surfaces (fs, spawn, display, debug) are on the TypeScript Host
 * object, wired by createEmX11() in src/api/.
 */

import { RootCanvas } from '../runtime/canvas.js';
import type { RootCanvasOptions } from '../runtime/canvas.js';
import { ensureDebugFlags } from '../runtime/debug-flags.js';
import { Renderer, AutoSnapshotManager } from './render/index.js';
import { absOrigin } from './render/window-tree.js';
import { dumpWindows as renderDumpWindows } from './render/hit-test.js';
import { AtomManager } from './atom.js';
import { PropertyManager } from './property.js';
import { EventDispatcher } from './events.js';
import { ConnectionManager } from './connection.js';
import { WindowManager } from './window.js';
import { GcManager } from './gc.js';
import { InputBridge } from './devices.js';
import { GrabManager } from './grabs.js';
import { GlxManager } from './glx.js';
import { TextInputOverlay } from './text-input.js';
import { KeyboardLayoutManager } from './keyboard-layout.js';
import { KeyboardLockManager } from './keyboard-lock.js';
import type { LoadOptions } from '../loader/wasm.js';
import type {
  EmX11Host,
  EmscriptenModule,
  Point,
  ShapeRect,
} from '../types/emscripten.js';

export interface HostOptions extends RootCanvasOptions {
  /** Screen container. When autoResize is on, the container's client
   *  size drives the canvas and the X screen. Each Host observes its own
   *  container, so two instances on one page resize independently. */
  container?: HTMLElement | null;
  /** Follow the screen container. When true the canvas and the X screen
   *  take the container's client size, updated by a ResizeObserver. With
   *  no container the canvas parent is observed, and a host with no DOM
   *  parent falls back to the browser viewport. Off by default so
   *  fixed-size demos and headless probes keep the size they asked for. */
  autoResize?: boolean;
}

export class Host implements EmX11Host {
  readonly canvas: RootCanvas;
  readonly renderer: Renderer;
  /* Managers. Order in the field declarations doesn't matter; the
   * constructor body below sets them up in dependency order. */
  readonly atom: AtomManager;
  readonly property: PropertyManager;
  readonly events: EventDispatcher;
  readonly connection: ConnectionManager;
  readonly window: WindowManager;
  readonly gc: GcManager;
  readonly devices: InputBridge;
  readonly grabs: GrabManager;
  readonly glx: GlxManager;
  readonly textInput: TextInputOverlay;
  /** Layout-aware keymap manager. Fetches navigator.keyboard.getLayoutMap()
   *  once and pushes the layout into each wasm process before its first
   *  KeyPress fires. See keyboard-layout.ts. */
  readonly keyboardLayout: KeyboardLayoutManager;
  /** OS-key capture while fullscreen. Opt-in; off until a demo calls
   *  host.keyboard.lock.enable(). See keyboard-lock.ts. */
  readonly keyboardLock: KeyboardLockManager;

  constructor(options: HostOptions = {}) {
    this.canvas = new RootCanvas(options);
    this.resizeContainer = options.container ?? null;

    /* Construction order matters when a manager calls a sibling at
     * construction time. Most don't -- they only reach into siblings
     * at request-handling time, by which point all fields are set --
     * so the order below is mostly readability:
     *
     *   1. AtomManager has no deps.
     *   2. GcManager owns the pixmaps map; the renderer's pixmapLookup
     *      is a closure that reads it at paint time.
     *   3. Renderer takes the lookup closure and the canvas.
     *   4. Property/Events/Connection/Window all take the host ref;
     *      they reach siblings only inside method bodies.
     *   5. InputBridge attaches DOM listeners in its constructor and
     *      reads canvas/renderer state, so it goes last.
     *   6. Finally, WindowManager.installSharedRoot creates the root
     *      window and its solid background.
     */
    this.atom = new AtomManager();
    this.gc = new GcManager(this);
    this.renderer = new Renderer(this.canvas, (id) => this.gc.pixmapCanvas(id));
    this.property = new PropertyManager(this);
    this.events = new EventDispatcher(this);
    this.connection = new ConnectionManager(this);
    this.window = new WindowManager(this);
    this.devices = new InputBridge(this);
    this.grabs = new GrabManager(this);
    this.glx = new GlxManager(this.renderer);
    /* Hidden-textarea overlay for XIM. Constructor is a no-op in
     * headless / OffscreenCanvas mode -- pyodide-tk worker path drives
     * input through devices.push* directly and has no DOM. */
    this.textInput = new TextInputOverlay(this);
    this.keyboardLayout = new KeyboardLayoutManager();
    this.keyboardLock = new KeyboardLockManager();
    /* Fire-and-forget the getLayoutMap() fetch so the Promise is hot by
     * the time the first wasm process connects -- it'll await on the
     * same Promise. No-op (returns empty map) when the Keyboard API
     * isn't available. */
    void this.keyboardLayout.resolve();

    this.window.installSharedRoot();

    /* This instance's size. The C bridge reads it through getScreenSize,
     * so a client always applies the size of the Host it belongs to and
     * no page-level slot is involved. */
    this.screenSize = {
      width: this.canvas.cssWidth,
      height: this.canvas.cssHeight,
    };

    /* Opt-in container following. Installed after the root window exists
     * so the first resize can configure it. */
    if (options.autoResize) this.enableAutoResize();

    /* installSharedRoot depends on canvas, renderer, connection, and gc
     * being initialised above. If this assertion fires, a field init was
     * moved after installSharedRoot — reorder it back. */
    if (
      typeof Module !== 'undefined' &&
      (Module as Record<string, unknown>)['emX11Debug']
    ) {
      const root = this.renderer.windows.get(this.window.getRootWindow());
      if (!root) {
        throw new Error(
          'em-x11: Host constructor ordering error — installSharedRoot ' +
          'ran before renderer / gc / connection were initialised',
        );
      }
    }
  }

  /** Tear down DOM state owned by this Host (DOM listeners on
   *  window/document/canvas, the hidden IME textarea). Safe to call
   *  on a headless / remote-mode Host (downstream dispose() are
   *  no-ops there). Idempotent. Use when reloading a Host (HMR,
   *  multi-canvas test harness) so previous-instance closures stop
   *  pinning the prior `this`. */
  dispose(): void {
    this.devices.dispose();
    this.textInput.dispose();
    this.keyboardLock.disable();
    if (this.autoResizeListener) {
      window.removeEventListener('resize', this.autoResizeListener);
      this.autoResizeListener = null;
    }
    if (this.autoResizeObserver) {
      this.autoResizeObserver.disconnect();
      this.autoResizeObserver = null;
    }
  }

  /** Current size of this Host's X screen. Read by the C bridge that a
   *  suspended client runs when it resumes, and by diagnostics. Never
   *  shared between instances. */
  getScreenSize(): { width: number; height: number } {
    return { width: this.screenSize.width, height: this.screenSize.height };
  }

  /** Screen size of this instance. Updated by resizeScreen only. */
  private screenSize: { width: number; height: number };

  /** Container this Host follows when autoResize is on. Null means the
   *  canvas parent, and with no parent the browser viewport. */
  private readonly resizeContainer: HTMLElement | null;

  /** Observes the screen container. Owned by this Host only. */
  private autoResizeObserver: ResizeObserver | null = null;

  /** Fallback viewport listener, used only when there is no container and
   *  no canvas parent. */
  private autoResizeListener: (() => void) | null = null;

  private enableAutoResize(): void {
    if (this.canvas.headless) return;
    const surface = this.canvas.surface;
    const parent =
      this.resizeContainer ??
      (typeof HTMLElement !== 'undefined' && surface instanceof HTMLElement
        ? surface.parentElement
        : null);
    if (parent && typeof ResizeObserver !== 'undefined') {
      this.autoResizeObserver = new ResizeObserver(() => {
        this.applyContainerSize(parent);
      });
      this.autoResizeObserver.observe(parent);
      this.applyContainerSize(parent);
      return;
    }
    if (typeof window === 'undefined') return;
    const apply = (): void => {
      this.resizeScreen(window.innerWidth, window.innerHeight);
    };
    this.autoResizeListener = apply;
    window.addEventListener('resize', apply);
    apply();
  }

  private applyContainerSize(container: HTMLElement): void {
    const width = container.clientWidth;
    const height = container.clientHeight;
    if (width > 0 && height > 0) this.resizeScreen(width, height);
  }

  /** Resize the X screen. The canvas becomes width x height, the root
   *  window follows, every client's Display learns the new size through
   *  em_x11_screen_resize, and suspended waits are woken so a client
   *  blocked in poll() re-probes with the new size.
   *
   *  This instance's size is recorded before the per-client calls. A
   *  client whose wasm stack is mid-suspension may refuse the direct
   *  entry; its wait core then reads the instance size on resume, so the
   *  resize is never lost. */
  resizeScreen(width: number, height: number): void {
    const nextWidth = Math.max(1, Math.round(width));
    const nextHeight = Math.max(1, Math.round(height));
    if (
      nextWidth === this.canvas.cssWidth &&
      nextHeight === this.canvas.cssHeight
    ) {
      return;
    }
    this.canvas.resize(nextWidth, nextHeight);
    this.window.onConfigure(
      0,
      this.window.getRootWindow(),
      0,
      0,
      nextWidth,
      nextHeight,
    );

    const nextSize = { width: nextWidth, height: nextHeight };
    this.screenSize = nextSize;

    for (const conn of this.connection.values()) {
      if (!conn.module) continue;
      try {
        conn.module.ccall(
          'em_x11_screen_resize',
          null,
          ['number', 'number'],
          [nextWidth, nextHeight],
        );
      } catch {
        /* Missing export in an older build, or a stack that is suspended
         * right now. The instance size is applied on resume. */
      }
    }

    this.wakeSuspendedClients();
    this.renderer.composeNow();
  }

  /** Resolve every live JSPI suspension without entering any wasm stack.
   *  This mirrors em_x11_wait_wake() on the JS side and is the only safe
   *  way to wake a client whose stack is currently suspended. */
  private wakeSuspendedClients(): void {
    const waiters = (globalThis as Record<string, unknown>)['emX11WakeWaiters'] as
      | Array<(woken: number) => void>
      | undefined;
    if (!waiters) return;
    for (const wake of waiters.slice()) wake(1);
  }

  /** Install this Host under Module?.['emX11Host'] (flat Module property,
   *  per emscripten convention) so EM_JS bodies in bridges.c can reach
   *  it via `Module?.['emX11Host']`.  Also initialises Module?.['emX11Caches']
   *  and Module?.['emX11Debug'] (internal scratchpads shared by the bridges).
   *
   *  Must be called BEFORE any wasm module starts. createEmX11()
   *  does this for you. */
  attachToBridge(): void {
    // Always initialise module-level debug state so Host TS code
    // (hit-test, window-tree, draw, devices) can read it even when
    // Module is not a global (L2/L3 — user's ES module scope).
    const dbg = ensureDebugFlags();
    const surface = this._buildDebugSurface(dbg);

    const M = (typeof Module !== 'undefined' ? Module : null) as
      | Record<string, unknown>
      | null;
    if (M) {
      M['emX11Host'] = this;
      if (!M['emX11Caches']) M['emX11Caches'] = {};
      M['emX11Debug'] = surface;
    }
    // Fallback for L2/L3 paths where Module isn't a global yet
    // (createEmX11 before any emscripten factory runs).
    (globalThis as any).__emX11Debug = surface;
    // Side-module path (Pyodide dlopen in a Worker): Module isn't a
    // global and the side module's own Module scope doesn't inherit
    // from it.  Export the Host on globalThis so em_x11_js_open_display
    // can find it before open() writes it onto the side module's scope.
    (globalThis as Record<string, unknown>).__emX11Host = this;
  }

  /** Build the debug surface exposed as Module['emX11Debug'].
   *  Combines trace flags (from debug-flags.ts) with pixel-dump
   *  methods and auto-snapshot controls. */
  private _buildDebugSurface(dbg: ReturnType<typeof ensureDebugFlags>) {
    const host = this;

    function autoSnapshotMgr(): AutoSnapshotManager {
      if (!host.renderer.autoSnapshot) {
        host.renderer.autoSnapshot = new AutoSnapshotManager();
      }
      return host.renderer.autoSnapshot;
    }

    function autoSnapshot() {
      const mgr = autoSnapshotMgr();
      return {
        get enabled() { return mgr.config.enabled; },
        set enabled(v: boolean) { mgr.config.enabled = v; },
        get events() { return mgr.config.events; },
        set events(v) { mgr.config.events = v; },
        get maxSnapshots() { return mgr.config.maxSnapshots; },
        set maxSnapshots(v: number) { mgr.config.maxSnapshots = v; },
        get snapshots() { return mgr.snapshots; },
        snapshotNow: (windowId: number) => mgr.snapshotNow(host.renderer, windowId),
        show: () => mgr.show(),
        clear: () => mgr.clear(),
      };
    }

    return {
      // trace flags
      get traceHit() { return dbg.traceHit; },
      set traceHit(v: boolean) { dbg.traceHit = v; },
      get traceHitNext() { return dbg.traceHitNext; },
      set traceHitNext(v: boolean) { dbg.traceHitNext = v; },
      get traceMotion() { return dbg.traceMotion; },
      set traceMotion(v: boolean) { dbg.traceMotion = v; },
      get traceButton() { return dbg.traceButton; },
      set traceButton(v: boolean) { dbg.traceButton = v; },
      get tracePaint() { return dbg.tracePaint; },
      set tracePaint(v: boolean) { dbg.tracePaint = v; },
      get traceCBtn() { return dbg.traceCBtn; },
      set traceCBtn(v: boolean) { dbg.traceCBtn = v; },
      get traceCMot() { return dbg.traceCMot; },
      set traceCMot(v: boolean) { dbg.traceCMot = v; },
      get traceMove() { return dbg.traceMove; },
      set traceMove(v: boolean) { dbg.traceMove = v; },
      get traceQp() { return dbg.traceQp; },
      set traceQp(v: boolean) { dbg.traceQp = v; },

      // state dumpers
      dumpWindows: () => renderDumpWindows(host.renderer),
      dumpGrabs: () => host.grabs.dump(),

      // pixel dump
      dumpWindow: (id: number) => host.renderer.dumpWindow(id),
      dumpComposite: () => host.renderer.dumpComposite(),
      dumpWindowCompare: (id: number) => host.renderer.dumpWindowCompare(id),

      // auto-snapshot (lazy init on first access)
      get autoSnapshot() { return autoSnapshot(); },
    };
  }

  launchClient(opts: LoadOptions): Promise<{ connId: number; module: EmscriptenModule }> {
    return this.connection.launchClient(opts);
  }

  waitForSubstructureRedirect(winId: number, timeoutMs?: number): Promise<number> {
    return this.events.waitForSubstructureRedirect(winId, timeoutMs);
  }

  /* -- EmX11Host: lifecycle --------------------------------------------- */

  onInit(screenWidth: number, screenHeight: number): void {
    this.renderer.clearXorOverlay();
    this.gc.onInit(screenWidth, screenHeight);
  }
  openDisplay(rawModule: { ccall: (...args: unknown[]) => unknown }): { connId: number; xidBase: number; xidMask: number } {
    return this.connection.open(rawModule);
  }
  closeDisplay(connId: number): void {
    this.connection.close(connId);
  }
  getRootWindow(): number {
    return this.window.getRootWindow();
  }
  getWindowChildren(parent: number): number[] {
    return this.window.childrenOf(parent);
  }

  /** Parent of `id` in the host's cross-connection tree, or 0 (None) for
   *  the root and unknown ids. XQueryTree hands this back to clients;
   *  Tk's reparent walk needs it to stop at the root when a WM owns the
   *  client's frame. */
  getWindowParent(id: number): number {
    return this.renderer.windows.get(id)?.parent ?? 0;
  }
  getPointerXY(): Point {
    return this.devices.getPointerXY();
  }
  getWindowAttrs(id: number): {
    x: number; y: number; width: number; height: number;
    mapped: boolean; overrideRedirect: boolean; borderWidth: number;
  } | null {
    return this.window.getAttrs(id);
  }

  /** Authoritative cumulative absolute origin for a window, computed
   *  from Host's full tree. C-side per-display tables only see windows
   *  that connection created, so a reparented client (e.g. xcalc shell
   *  under a twm-owned frame) walks its parent chain into a None and
   *  treats its shell's recorded local position as absolute -- which
   *  loses the frame's offset and lands every Motion/ButtonPress event
   *  at coords offset by `frame.position`. The resulting symptom: hover
   *  highlights the wrong widget, Xt's button text disappears (the
   *  *wrong* widget gets ClearArea+Expose), xeyes' SHAPE clears the
   *  eye sockets to background pixel.
   *
   *  Returning {ax, ay} from the renderer's full tree closes the gap.
   *  C-side window_abs_origin uses this as a fallback when the parent
   *  isn't in its own table. */
  getWindowAbsOrigin(id: number): { ax: number; ay: number } | null {
    const win = this.renderer.windows.get(id);
    if (!win) return null;
    /* Same fn the paint path uses, so input and pixels stay in lockstep. */
    return absOrigin(this.renderer, win);
  }

  /** Is `ancestor` in the parent chain of `descendant`?  Used by
   *  enterleave.c's win_is_inferior_of for cross-connection windows. */
  isAncestor(ancestor: number, descendant: number): boolean {
    if (ancestor === 0 || descendant === 0 || ancestor === descendant) return false;
    let cur = this.renderer.windows.get(descendant);
    for (let guard = 0; cur && guard < 128; guard++) {
      if (cur.parent === ancestor) return true;
      if (cur.parent === 0) break;
      const next = this.renderer.windows.get(cur.parent);
      if (!next) break;
      cur = next;
    }
    return false;
  }

  /** Parent of a window in the host's full tree.  Returns 0 if unknown
   *  or at root.  Used by enterleave.c's sprite-trace construction. */
  getParent(window: number): number {
    const win = this.renderer.windows.get(window);
    return win ? win.parent : 0;
  }

  /** Nearest common ancestor of two windows in the host's tree.
   *  Returns 0 if none found.  Used by enterleave.c's nonlinear
   *  crossing path. */
  commonAncestor(a: number, b: number): number {
    if (a === 0 || b === 0) return 0;
    if (a === b) return a;

    /* Collect ancestors of a */
    const ancestors = new Set<number>();
    let cur: number | undefined = a;
    for (let guard = 0; cur && guard < 128; guard++) {
      ancestors.add(cur);
      const win = this.renderer.windows.get(cur);
      if (!win || win.parent === 0) break;
      cur = win.parent;
    }

    /* Walk up from b, first hit wins */
    cur = b;
    for (let guard = 0; cur && guard < 128; guard++) {
      if (ancestors.has(cur)) return cur;
      const win = this.renderer.windows.get(cur);
      if (!win || win.parent === 0) break;
      cur = win.parent;
    }
    return 0;
  }

  /** Cross-connection bounding-shape lookup. Returns:
   *    null  -- window unknown to the host
   *    []    -- window known, but no bounding shape (rectangular)
   *    [..]  -- the rects (window-local coords), as last set via XShape*
   *  twm uses this so XShapeQueryExtents on a foreign client (xeyes)
   *  reports boundingShaped=true and XShapeCombineShape can copy the
   *  source rects onto twm's frame. Without this the WM frame stays
   *  rectangular and clicks in the shape's hole hit the frame instead
   *  of passing through to whatever's behind. */
  getWindowShape(id: number): ShapeRect[] | null {
    const win = this.renderer.windows.get(id);
    if (!win) return null;
    return win.shape ? win.shape.slice() : [];
  }

  /* -- EmX11Host: window structure -------------------------------------- */

  onWindowCreate(
    connId: number, id: number, parent: number,
    x: number, y: number, width: number, height: number,
    borderWidth: number, borderPixel: number,
    bgType: number, bgValue: number,
  ): void {
    this.window.onCreate(connId, id, parent, x, y, width, height, borderWidth, borderPixel, bgType, bgValue);
  }
  onWindowSetBorder(id: number, borderWidth: number, borderPixel: number): void {
    this.window.onSetBorder(id, borderWidth, borderPixel);
  }
  onWindowSetBg(id: number, bgType: number, bgValue: number): void {
    this.window.onSetBg(id, bgType, bgValue);
  }
  onWindowSetBgPixmap(id: number, pmId: number): void {
    this.window.onSetBgPixmap(id, pmId);
  }
  onWindowConfigure(connId: number, id: number, x: number, y: number, w: number, h: number): void {
    this.window.onConfigure(connId, id, x, y, w, h);
  }
  onWindowMap(connId: number, id: number): void { this.window.onMap(connId, id); }
  onWindowUnmap(connId: number, id: number): void { this.window.onUnmap(connId, id); }
  onWindowDestroy(id: number): void { this.window.onDestroy(id); }
  onWindowRaise(id: number): void { this.window.onRaise(id); }
  onWindowLower(id: number): void { this.window.onLower(id); }
  onSelectInput(connId: number, id: number, mask: number): void {
    this.events.onSelectInput(connId, id, mask);
  }
  onShapeSelectInput(connId: number, window: number, mask: number): void {
    this.events.onShapeSelectInput(connId, window, mask);
  }
  onSetOverrideRedirect(id: number, flag: boolean): void {
    this.window.onSetOverrideRedirect(id, flag);
  }
  onWindowSetBitGravity(id: number, gravity: number): void {
    this.window.onSetBitGravity(id, gravity);
  }
  onWindowSetCursor(id: number, cursor: number): void {
    this.window.onSetCursor(id, cursor);
  }
  onSetGrabCursor(cursor: number): void {
    this.devices.setGrabCursor(cursor);
  }
  onReparentWindow(id: number, parent: number, x: number, y: number): void {
    this.window.onReparent(id, parent, x, y);
  }

  /* -- EmX11Host: GC drawing -------------------------------------------- */

  onClearArea(id: number, x: number, y: number, w: number, h: number): void {
    this.gc.onClearArea(id, x, y, w, h);
  }
  onFillRect(id: number, x: number, y: number, w: number, h: number, color: number): void {
    this.gc.onFillRect(id, x, y, w, h, color);
  }
  onFillStippledRect(
    dstId: number, x: number, y: number, w: number, h: number,
    fg: number, bg: number, stippleId: number,
    tsX: number, tsY: number, opaque: boolean,
  ): void {
    this.gc.onFillStippledRect(dstId, x, y, w, h, fg, bg, stippleId, tsX, tsY, opaque);
  }
  onDrawLine(
    id: number, x1: number, y1: number, x2: number, y2: number,
    color: number, lineWidth: number, gcFunction: number, subwindowMode: number,
  ): void {
    this.gc.onDrawLine(
      id, x1, y1, x2, y2, color, lineWidth, gcFunction, subwindowMode,
    );
  }
  onDrawXorRect(
    id: number, x1: number, y1: number, x2: number, y2: number,
    color: number, lineWidth: number, subwindowMode: number,
  ): void {
    this.gc.onDrawXorRect(
      id, x1, y1, x2, y2, color, lineWidth, subwindowMode,
    );
  }
  onDrawArc(
    id: number, x: number, y: number, w: number, h: number,
    angle1: number, angle2: number, color: number, lineWidth: number,
  ): void {
    this.gc.onDrawArc(id, x, y, w, h, angle1, angle2, color, lineWidth);
  }
  onFillArc(
    id: number, x: number, y: number, w: number, h: number,
    angle1: number, angle2: number, color: number,
  ): void {
    this.gc.onFillArc(id, x, y, w, h, angle1, angle2, color);
  }
  onFillPolygon(id: number, points: Point[], shape: number, mode: number, color: number): void {
    this.gc.onFillPolygon(id, points, shape, mode, color);
  }
  onDrawPoints(id: number, points: Point[], mode: number, color: number): void {
    this.gc.onDrawPoints(id, points, mode, color);
  }
  onDrawString(
    id: number, x: number, y: number, font: string, text: string,
    fgColor: number, bgColor: number, imageMode: number,
  ): void {
    this.gc.onDrawString(id, x, y, font, text, fgColor, bgColor, imageMode);
  }
  onFlush(): void { this.gc.onFlush(); }
  onFlushRoundtrip(): void {
    /* Hook for XSync: commit any deferred rendering before events are
     * discarded. Currently a no-op; see bridges.c em_x11_js_flush_roundtrip. */
  }
  onWindowShape(id: number, rects: ShapeRect[]): void { this.gc.onWindowShape(id, rects); }

  /* -- EmX11Host: passive button grab dispatch -------------------------- */

  onGrabButton(
    window: number,
    button: number,
    modifiers: number,
    ownerEvents: boolean,
    eventMask: number,
    pointerMode: number,
    keyboardMode: number,
    confineTo: number,
    cursor: number,
  ): void {
    this.grabs.add(
      window, button, modifiers, ownerEvents, eventMask,
      pointerMode, keyboardMode, confineTo, cursor,
    );
  }
  onUngrabButton(window: number, button: number, modifiers: number): void {
    this.grabs.remove(window, button, modifiers);
  }
  /** C-side implicit grab started (ButtonPress).  Records which wasm
   *  module holds the implicit grab so subsequent Motion + ButtonRelease
   *  events route to the correct module. */
  onImplicitGrabStart(connId: number, _window: number): void {
    const conn = this.connection.get(connId);
    if (conn?.module) this.devices.implicitDragModule = conn.module;
  }
  /** C-side implicit grab ended (final ButtonRelease or grab teardown). */
  onImplicitGrabEnd(_connId: number): void {
    this.devices.implicitDragModule = null;
  }

  /** XGrabPointer / XUngrabPointer: install or release an active
   *  pointer grab on behalf of the calling wasm. Forwards to the input
   *  bridge, which redirects subsequent button + motion delivery. */
  onGrabPointer(connId: number, window: number, _ownerEvents: boolean): void {
    this.devices.setActivePointerGrab(connId, window);
  }
  onUngrabPointer(): void {
    this.devices.clearActivePointerGrab();
    /* Resize/move end: the compositor may have composed with a stale
     * shapeMask between configureWindow (which rebuilds it from old
     * win.shape) and setWindowShape (which updates both win.shape and
     * the mask from the client's XShapeCombineRectangles).  Snapshot +
     * recompute + paintExposedRegions catches any missed clip changes,
     * mirroring the XRaiseWindow-triggered repaint at the start of the
     * next drag. */
    const exposed = this.renderer.refreshExposeAll();
    this.events.pushExposesForRegions(exposed, null);
  }

  /** Defer-and-coalesce pointer-window repoll, scheduled by C-side
   *  XMapWindow / XUnmapWindow on state change. Bouncing through a
   *  microtask breaks the synchronous map → crossing → handle → map
   *  chain that wedged twm: the actual repoll runs only after the
   *  caller's wasm dispatch has unwound, so any logic chained off the
   *  new crossing happens on a fresh dispatch frame. Microtask (vs
   *  setTimeout(0)) fires before the next macrotask -- sooner than
   *  browser-clamped setTimeout minimum -- so twm's menu pop-up case
   *  (XMapWindow(menu) immediately followed by entering the menu loop
   *  that gates UpdateMenu on `mr->entered`) still gets its EnterNotify
   *  before the first UpdateMenu pass. Per-conn coalescing collapses a
   *  Tk widget-realize burst (N maps in one frame) into a single repoll.
   *
   *  We resolve the window-under-pointer here on the host side and pass
   *  it as a hint to the C side, instead of letting C re-run hit-test
   *  via dpy->windows[]. The C-side hit_test in event.c walks by tree
   *  depth + first-found and ignores stack order, so it picks the wrong
   *  sibling when twm raises a decoration above its primary window
   *  (root menu's shadow is XRaiseWindow'd before menu->w is mapped:
   *  shadow created earlier → first-found returns shadow even though
   *  host's stack-order-aware findWindowAt correctly puts menu on top).
   *  emit_crossing's mask check then drops the Enter on shadow because
   *  shadow doesn't select EnterWindowMask, twm's ActiveMenu->entered
   *  never flips, UpdateMenu's gate at menus.c:512 spins, no item ever
   *  highlights. Trusting the host's hit-test closes the gap. */
  private repollScheduled = new Set<number>();
  onScheduleRepoll(connId: number): void {
    if (this.repollScheduled.has(connId)) return;
    this.repollScheduled.add(connId);
    queueMicrotask(() => {
      this.repollScheduled.delete(connId);
      const conn = this.connection.get(connId);
      const mod = conn?.module;
      if (!mod) return;
      const { x, y } = this.devices.getPointerXY();
      const cur = this.renderer.findWindowAt(x, y) ?? 0;
      try {
        mod.ccall(
          'em_x11_repoll_pointer_window_hint_now',
          null,
          ['number'],
          [cur],
        );
      } catch {
        /* swallow: a torn-down conn is benign here */
      }
    });
  }

  /** XSetInputFocus from any module. The WM uses this to hand keyboard
   *  control off to a client whose own window did NOT subscribe to
   *  ButtonPressMask -- without this, our press-driven focus tracker
   *  would still point at the WM frame and keys would never reach the
   *  app. */
  onSetInputFocus(window: number): void {
    this.devices.setExplicitFocus(window);
  }

  /* -- exec-self (twm F_RESTART) ---------------------------------------- */

  /** Per-connection respawn handlers, populated by ProcessImpl when its
   *  connection lands and consumed when the wasm calls execvp via the
   *  process.c override. The handler tears down + re-launches into the
   *  same Process handle so callers that hold a `Process` reference
   *  (launchTwm's awaiter) keep their handle valid across the restart. */
  private execHandlers = new Map<number, (argv: string[]) => void>();

  registerExecHandler(connId: number, handler: (argv: string[]) => void): void {
    this.execHandlers.set(connId, handler);
  }
  unregisterExecHandler(connId: number): void {
    this.execHandlers.delete(connId);
  }

  onExecSelf(connId: number, argv: string[]): void {
    const handler = this.execHandlers.get(connId);
    if (!handler) {
      console.warn(`[em-x11] onExecSelf: no handler for conn ${connId}`);
      return;
    }
    /* Defer to a fresh macrotask so the respawn launches OUTSIDE the
     * JSPI suspend triggered by the wasm's exit(): boot of the new
     * Module needs a clean JS stack, not one held mid-suspend by the
     * dying wasm. */
    setTimeout(() => {
      try {
        handler(argv);
      } catch (err) {
        console.error('[em-x11] exec-self respawn failed:', err);
      }
    }, 0);
  }

  /* -- EmX11Host: cross-process signals (signal.c) ---------------------- */

  /** Cross-process kill(): find the target wasm module by pid (=connId)
   *  and ccall em_x11_signal_set_pending on it. The signal is delivered
   *  at the target's next cooperative yield point (emscripten_sleep,
   *  XNextEvent, poll, etc.). No-op for unknown pids or exited modules. */
  onSignalDeliver(pid: number, sig: number): void {
    const conn = this.connection.get(pid);
    if (!conn || !conn.module) return;
    try {
      conn.module.ccall(
        'em_x11_signal_set_pending',
        null,
        ['number'],
        [sig],
      );
    } catch {
      /* Target module may have exited between lookup and ccall. */
    }
  }

  /* -- EmX11Host: posix_spawn (fork.c) ---------------------------------- */

  /** posix_spawn bridge. Delegates to ConnectionManager.posixSpawn which
   *  pre-allocates a connId, fires off async wasm loading, and returns
   *  the child's pid synchronously. */
  onPosixSpawn(path: string, args: string[], env: string[]): number {
    return this.connection.posixSpawn(path, args, env);
  }

  /* -- EmX11Host: XIM (xim_bridge.c) ------------------------------------------- */

  /** XSetICFocus on any module. Tk fires this when its focus moves
   *  between entries / texts. The hidden textarea overlay grabs DOM
   *  focus and starts following the caret. */
  onXimSetFocus(window: number): void {
    this.textInput.setFocus(window);
  }
  onXimClearFocus(): void {
    this.textInput.clearFocus();
  }
  /** XSetICValues(XNSpotLocation): caret moved inside the focused widget.
   *  (window-local pixels). Overlay translates to viewport coords and
   *  repositions itself so the OS IME candidate window stays anchored. */
  onXimSetSpot(window: number, x: number, y: number): void {
    this.textInput.setSpot(window, x, y);
  }

  /* -- EmX11Host: Tcl notifier wake signals ---------------------------- */

  /** Wake target for the Tcl notifier. Hosts register their pump's
   *  scheduler here (typically via emX11.display.installEventLoopWake).
   *  When unset, setTimer/alert bridges from libem_x11 are no-ops --
   *  callers without a pump (test harnesses, demos that never enter
   *  Tk's event loop) don't need to install anything. */
  private eventLoopWake: { onTimer: (ms: number) => void; onAlert: () => void } | null = null;

  installEventLoopWake(wake: { onTimer: (ms: number) => void; onAlert: () => void } | null): void {
    this.eventLoopWake = wake;
  }

  /** Bridge target for libem_x11/notifier.c real_SetTimer. ms < 0 means
   *  "no timer scheduled" (Tcl passed timePtr == NULL); otherwise
   *  schedule a pump wake at +ms relative. The host pump translates
   *  this to a real setTimeout / Atomics.wait timeout as appropriate. */
  onTclSetTimer(ms: number): void {
    this.eventLoopWake?.onTimer(ms);
  }

  /** Bridge target for libem_x11/notifier.c real_AlertNotifier. Tcl's
   *  cross-thread "break out of waitForEvent" primitive. Hosts use
   *  this to drive an immediate drain regardless of the current timer
   *  schedule. */
  onTclAlertNotifier(): void {
    this.eventLoopWake?.onAlert();
  }


  /* -- EmX11Host: pixmaps + drawable copies + Shape --------------------- */

  onPixmapCreate(id: number, width: number, height: number, depth: number): void {
    this.gc.onPixmapCreate(id, width, height, depth);
  }
  onPixmapDestroy(id: number): void { this.gc.onPixmapDestroy(id); }
  onShapeCombineMask(
    destId: number, srcId: number, xOff: number, yOff: number, op: number,
  ): void {
    this.gc.onShapeCombineMask(destId, srcId, xOff, yOff, op);
  }
  onCopyArea(
    srcId: number, dstId: number, srcX: number, srcY: number,
    w: number, h: number, dstX: number, dstY: number,
  ): void {
    this.gc.onCopyArea(srcId, dstId, srcX, srcY, w, h, dstX, dstY);
  }
  onCopyPlane(
    srcId: number, dstId: number, srcX: number, srcY: number,
    w: number, h: number, dstX: number, dstY: number,
    plane: number, fg: number, bg: number, applyBg: boolean,
  ): void {
    this.gc.onCopyPlane(srcId, dstId, srcX, srcY, w, h, dstX, dstY, plane, fg, bg, applyBg);
  }
  onPutImage(
    dstId: number, dstX: number, dstY: number, w: number, h: number,
    format: number, depth: number, bytesPerLine: number,
    data: Uint8Array, fg: number, bg: number,
  ): void {
    this.gc.onPutImage(dstId, dstX, dstY, w, h, format, depth, bytesPerLine, data, fg, bg);
  }

  /** Read pixel data from a drawable (window backing or pixmap canvas).
   *  Used by XGetImage. Transparent pixels (alpha == 0) are filled with
   *  the window's effective background colour so Tk's BlendComplexAlpha
   *  gets a fully-opaque source and its alpha-compositing math doesn't
   *  produce black for semi-transparent areas of photo images. */
  readDrawablePixels(
    drawable: number, x: number, y: number, w: number, h: number,
  ): Uint8Array | null {
    let canvas: OffscreenCanvas | null = null;
    let bgFallback = 0xd9d9d9;

    const win = this.renderer.windows.get(drawable);
    if (win) {
      canvas = win.backingSurface;
      if (win.bgType === 'pixel') {
        bgFallback = win.background;
      } else {
        bgFallback = this.findEffectiveBg(win);
      }
    } else {
      canvas = this.gc.pixmapCanvas(drawable);
    }
    if (!canvas) return null;
    const ctx = canvas.getContext('2d');
    if (!ctx) return null;
    const img = ctx.getImageData(x, y, w, h);
    const src = img.data;
    const len = w * h * 4;
    const out = new Uint8Array(len);
    const bgR = (bgFallback >> 16) & 0xff;
    const bgG = (bgFallback >> 8) & 0xff;
    const bgB = bgFallback & 0xff;
    /* Canvas getImageData returns RGBA (R at offset 0). Xlib expects
     * BGRA (B at offset 0). The swap below is intentional, not a
     * copy-paste error: R←B, G←G, B←R, A←A. */
    for (let i = 0; i < len; i += 4) {
      if (src[i + 3] === 0) {
        out[i]     = bgB;
        out[i + 1] = bgG;
        out[i + 2] = bgR;
        out[i + 3] = 0xff;
      } else {
        out[i]     = src[i + 2]!;
        out[i + 1] = src[i + 1]!;
        out[i + 2] = src[i]!;
        out[i + 3] = src[i + 3]!;
      }
    }
    return out;
  }

  private findEffectiveBg(win: import('./render/types.js').ManagedWindow): number {
    let cur = win.parent;
    for (let safety = 0; safety < 128; safety++) {
      if (cur === 0) break;
      const w = this.renderer.windows.get(cur);
      if (!w) break;
      if (w.bgType === 'pixel') return w.background;
      /* bgType==='pixmap': w.background is a Pixmap XID, not a color.
       * Skip it — we can't resolve a tiled pattern to a single solid. */
      cur = w.parent;
    }
    /* Guard tripped: window tree is deeper than 128 or corrupt. */
    console.warn(
      `em-x11: findEffectiveBg hit guard limit for window ${win.id}, ` +
      `falling back to default background`,
    );
    return 0xd9d9d9;
  }

  /* -- EmX11Host: atoms + properties ------------------------------------ */

  internAtom(name: string, onlyIfExists: boolean): number {
    return this.atom.intern(name, onlyIfExists);
  }
  getAtomName(atom: number): string | null {
    return this.atom.nameOf(atom);
  }
  changeProperty(
    window: number, atom: number, type: number,
    format: 8 | 16 | 32, mode: number,
    data: Uint8Array,
  ): boolean {
    return this.property.change(window, atom, type, format, mode, data);
  }
  peekProperty(
    window: number, atom: number, reqType: number,
    longOffset: number, longLength: number, deleteFlag: boolean,
  ): {
    found: boolean; type: number; format: number;
    nitems: number; bytesAfter: number; data: Uint8Array;
  } | null {
    return this.property.peek(window, atom, reqType, longOffset, longLength, deleteFlag);
  }
  deleteProperty(window: number, atom: number): void {
    this.property.delete(window, atom);
  }
  listProperties(window: number): number[] {
    return this.property.list(window);
  }
}
