/**
 * Connection manager. One Connection per wasm client (XOpenDisplay).
 * Tracks the bound EmscriptenModule for ccall-back routing, the XID
 * range allocated to the client (x11protocol.txt §869/§935), and the
 * windows the client owns so they can be torn down at XCloseDisplay.
 *
 * Also coordinates the launch handoff: launchClient awaits the
 * Emscripten factory, while the wasm's main() runs synchronously
 * inside that await and calls XOpenDisplay early. The pendingLaunch
 * slot lets openDisplay tell launchClient which connection id the
 * new module ended up with.
 */

import type { Host } from './index.js';
import { loadWasm, type LoadOptions } from '../loader/wasm.js';
import type { EmscriptenModule } from '../types/emscripten.js';
import { XID_PER_CONN, XID_MASK, StructureNotifyMask, SubstructureNotifyMask } from './constants.js';

/** The slice of an Emscripten Module the host actually invokes through.
 *  EmscriptenModule satisfies this; the Pyodide path supplies a shim
 *  that resolves names through LDSO.loadedLibsByName since side-module
 *  exports don't live on the main `_module`. Signature mirrors the
 *  local EmscriptenModule.ccall so the static archive (tcldide) path
 *  stays a drop-in. */
export interface ModuleCcallSurface {
  ccall(
    name: string,
    returnType: string | null,
    argTypes: string[],
    args: unknown[],
  ): unknown;
}

export interface Connection {
  connId: number;
  xidBase: number;
  xidMask: number;
  /** Registered after launchClient loads the wasm. Null for a
   *  "headless" connection (test harness or legacy demos that open
   *  their own wasm without going through launchClient). */
  module: ModuleCcallSurface | null;
  /** XIDs created by this connection; kept so we can clean them up
   *  when the client disconnects. */
  ownedWindows: Set<number>;
}

/** Subset of the Pyodide main Module used to marshal `string` arguments
 *  into wasm memory before calling a side-module export. Side-module
 *  exports are bare wasm functions: emcc's cwrap string handling lives
 *  on the main Module, not on the side module, so callers that want to
 *  pass strings have to alloc + UTF-8-encode + free themselves. */
export interface SideModuleStringMarshaller {
  _malloc(size: number): number;
  _free(ptr: number): void;
  stringToUTF8(str: string, ptr: number, max: number): void;
  lengthBytesUTF8(str: string): number;
}

/** Build a ModuleCcallSurface from a Pyodide-loaded side module's
 *  exports (typically `pyodide._module.LDSO.loadedLibsByName[soPath].exports`).
 *  Numeric / pointer args pass through directly. `string` argTypes are
 *  marshalled via `marshaller`'s _malloc + stringToUTF8 (and freed
 *  after the call). Without this, the JS string would be coerced to
 *  NaN/0 by the wasm function entry, silently dropping the bytes
 *  (e.g. em_x11_set_pending_key_text getting NULL on every keypress). */
export function makeSideModuleSurface(
  exports: Record<string, (...args: unknown[]) => unknown>,
  marshaller?: SideModuleStringMarshaller,
): ModuleCcallSurface {
  return {
    ccall(name, _ret, argTypes, args) {
      const fn = exports[name];
      if (typeof fn !== 'function') {
        throw new Error(
          `em-x11: side-module export '${name}' not found (have ${Object.keys(exports).filter((k) => k.startsWith('emX11')).join(', ')})`,
        );
      }
      const allocated: number[] = [];
      const marshalled = args.map((arg, i) => {
        if (argTypes[i] !== 'string') return arg;
        if (arg === null || arg === undefined) return 0;
        if (!marshaller) {
          throw new Error(
            `em-x11: side-module ccall '${name}' has string arg but no marshaller was supplied to makeSideModuleSurface`,
          );
        }
        const s = String(arg);
        const len = marshaller.lengthBytesUTF8(s) + 1;
        const ptr = marshaller._malloc(len);
        marshaller.stringToUTF8(s, ptr, len);
        allocated.push(ptr);
        return ptr;
      });
      try {
        return fn(...marshalled);
      } finally {
        if (marshaller) {
          for (const ptr of allocated) marshaller._free(ptr);
        }
      }
    },
  };
}

/* Handoff slot used by launchClient so Host.openDisplay (called from
 * inside the wasm's main()) can find which Module instance is
 * currently booting. Because launchClient awaits serially, only one
 * launch can be pending at a time.
 *
 * `resolve`/`reject` settle the launch promise. They fire when
 * XOpenDisplay binds the connection, not when the Emscripten factory
 * resolves: with Asyncify, callMain awaits _main, and an event-loop
 * app's main never returns, so the factory promise stays pending
 * forever. The connection handshake is the first point where the
 * client is genuinely usable. */
interface PendingLaunch {
  connId: number;
  settled: boolean;
  resolve: (result: LaunchResult) => void;
  reject: (err: unknown) => void;
  handleExit: () => void;
}

interface LaunchResult {
  connId: number;
  module: EmscriptenModule;
}

export class ConnectionManager {
  private readonly connections = new Map<number, Connection>();
  private readonly windowToConn = new Map<number, number>();
  /** Exposes deferred during the bootstrap window between a connection's
   *  XOpenDisplay and the matching launchClient resolution. While the
   *  client's main() runs (including its first XMapWindow), conn.module
   *  is still null so a Host->C ccall would no-op. We stash the window
   *  IDs here and drain them in launchClient once `conn.module` lands.
   *  Keyed by connId; inner Set holds windows pending an Expose. */
  private readonly pendingExposes = new Map<number, Set<number>>();
  private nextConnId = 0;
  private pendingLaunch: PendingLaunch | null = null;
  /** When non-null, the next open() call will use this connId instead of
   *  allocating a new one. Set by posixSpawn() before fire-and-forget
   *  launching the child wasm; cleared by open() on consumption. */
  private pendingPosixSpawnConnId: number | null = null;
  /** Surface auto-bound to every future open() conn. Set by bindModule
   *  when called without an explicit connId — covers the Pyodide case
   *  where one wasm Module hosts multiple Tcl interps and each
   *  tkinter.Tk() opens its own display. Without this, only the first
   *  display gets routed and later widgets paint into the void. */
  private defaultModule: ModuleCcallSurface | null = null;

  constructor(private readonly host: Host) {}

  /** Load a wasm client and bind its Module to the connection that
   *  Host.openDisplay allocates during the module's startup path.
   *
   *  Sequencing (the subtle part): wasm main() runs during
   *  `loadWasm`'s factory. main() calls XOpenDisplay very early, which
   *  synchronously re-enters Host.openDisplay. We stash a PendingLaunch
   *  slot before starting the load so openDisplay can record the new
   *  connId into it and settle the launch promise.
   *
   *  The promise settles on that handshake rather than on loadWasm's
   *  resolution. Under Asyncify, callMain awaits _main, and an
   *  event-loop app (twm, xeyes, xcalc) never returns from main, so
   *  waiting for the factory would hang forever. loadWasm's own
   *  settlement still matters for two cases: a client that never opens
   *  a display (reject), and a load failure after the handshake (close
   *  the orphan connection).
   *
   *  Launches are serialized — if two callers race, the second will
   *  see pendingLaunch and throw. In practice callers await each
   *  launchClient in order. */
  async launchClient(opts: LoadOptions): Promise<LaunchResult> {
    if (this.pendingLaunch) {
      throw new Error('em-x11: launchClient is not reentrant; await the previous launch first');
    }
    let settleResolve!: (result: LaunchResult) => void;
    let settleReject!: (err: unknown) => void;
    const ready = new Promise<LaunchResult>((resolve, reject) => {
      settleResolve = resolve;
      settleReject = reject;
    });
    const pending: PendingLaunch = {
      connId: 0,
      settled: false,
      resolve: settleResolve,
      reject: settleReject,
      handleExit: () => {},
    };
    this.pendingLaunch = pending;

    /* Exit-cleanup hooks. Multiple paths because Emscripten's exit
     * machinery is unreliable under JSPI=1 with a long-running
     * event-loop main(): apps that exit() from inside a callback can
     * land in any of these (or, as observed for xcalc q, none of them
     * -- the wasm just stops without invoking proc_exit at all). See
     * memory: project_em_x11_wasm_exit_gap.md.
     *
     * What each catches when it does work:
     *   Module.quit     - throw site of _proc_exit; the main wasm-loop
     *                     exit() path. Captured at runtime init, so
     *                     MUST be passed in factory args.
     *   Module.onExit   - _proc_exit's pre-throw callback. Fires only
     *                     when noExitRuntime=false (also set in args).
     *   ccall wrapper   - exit() called synchronously inside a
     *                     JS-driven ccall (event handler). The throw
     *                     propagates up the ccall before _proc_exit. */
    let exitedHandled = false;
    const handleExit = (): void => {

      if (exitedHandled) return;
      const cid = pending.connId;
      if (cid === 0) {
        exitedHandled = true;
        return;
      }
      exitedHandled = true;
      this.close(cid);
    };
    pending.handleExit = handleExit;
    const factoryQuit = (_status: number, toThrow: unknown): void => {
      handleExit();
      throw toThrow;
    };
    const factoryOnExit = (): void => {
      handleExit();
    };

    const loadPromise = loadWasm({
      ...opts,
      quit: factoryQuit,
      onExit: factoryOnExit,
      moduleOverrides: {
        emX11Host: this.host,
        emX11NoAutoStart: true,
      },
    });
    loadPromise.then(
      (module) => {
        if (pending.settled) return;
        if (pending.connId !== 0) {
          this.completeLaunch(pending, module);
          return;
        }
        /* main() returned without ever calling XOpenDisplay. */
        pending.settled = true;
        if (this.pendingLaunch === pending) this.pendingLaunch = null;
        pending.reject(
          new Error(`em-x11: wasm at ${opts.glueUrl} finished loading without calling XOpenDisplay`),
        );
      },
      (err: unknown) => {
        /* loadWasm rejected after wasm main() already called XOpenDisplay:
         * a Connection + possibly deferred Exposes were inserted during
         * the load. Without cleanup, the orphan Connection lingers
         * forever and a later bindModule(undefined) — which picks the
         * "most-recently-opened" conn — would land on this dead slot. */
        if (pending.connId !== 0) {
          this.pendingExposes.delete(pending.connId);
          this.close(pending.connId);
        }
        if (!pending.settled) {
          pending.settled = true;
          if (this.pendingLaunch === pending) this.pendingLaunch = null;
          pending.reject(err);
        }
      },
    );
    return ready;
  }

  /** Finish a launch once the client has opened its display. Binds the
   *  exit-aware ccall surface, drains deferred Exposes, and settles the
   *  launch promise. Called from open() on the handshake path and from
   *  the loadWasm resolution handler for clients whose main() returns
   *  before the connection is observed (defensive; open() normally runs
   *  first because main() calls XOpenDisplay synchronously). */
  private completeLaunch(pending: PendingLaunch, module: EmscriptenModule): void {
    const conn = this.connections.get(pending.connId);
    if (!conn) {
      pending.settled = true;
      if (this.pendingLaunch === pending) this.pendingLaunch = null;
      pending.reject(new Error('em-x11: connection disappeared before the launch completed'));
      return;
    }
    /* Wrap ccall so ExitStatus throws from wasm event handlers trigger
     * connection cleanup. Store a ModuleCcallSurface wrapper on conn.module
     * rather than mutating module.ccall in place: if any code captured the
     * original module.ccall reference before this assignment, it would
     * bypass exit handling and leave dangling host-side state. */
    const rawCcall = module.ccall.bind(module);
    conn.module = {
      ccall(name, ret, argTypes, args) {
        try {
          return rawCcall(name, ret, argTypes, args);
        } catch (err) {

          if (err && (err as { name?: string }).name === 'ExitStatus') {
            pending.handleExit();
            return undefined;
          }
          throw err;
        }
      },
    };
    /* open() already pushed the keyboard layout, and the Exposes parked
     * while the connection had no Module can now be delivered. main() is
     * still inside XOpenDisplay, so the client's queue is reachable. */
    const deferred = this.pendingExposes.get(pending.connId);
    if (deferred) {
      for (const winId of deferred) {
        this.host.events.pushExposeForWindow(winId, module);
      }
      this.pendingExposes.delete(pending.connId);
    }
    pending.settled = true;
    if (this.pendingLaunch === pending) this.pendingLaunch = null;
    pending.resolve({ connId: pending.connId, module });
  }

  /** Synchronous half of posix_spawn: pre-allocate a connId, create a
   *  stub Connection, fire-and-forget the async wasm load, and return
   *  the pid (= connId) immediately.  The child's XOpenDisplay (called
   *  during loadWasm) finds the pre-allocated connId via
   *  pendingPosixSpawnConnId and reuses it rather than allocating a
   *  fresh one.
   *
   *  Returns -1 if a launch is already in progress (pendingLaunch is
   *  set — launches are serialized). */
  posixSpawn(glueUrl: string, args: string[], _env: string[]): number {
    if (this.pendingLaunch || this.pendingPosixSpawnConnId !== null) {
      return -1;
    }

    const connId = ++this.nextConnId;
    const xidBase = connId * XID_PER_CONN;
    this.connections.set(connId, {
      connId,
      xidBase,
      xidMask: XID_MASK,
      module: null,
      ownedWindows: new Set(),
    });
    this.pendingPosixSpawnConnId = connId;

    // Build LoadOptions from posix_spawn args.  args[0] is the program
    // name by POSIX convention; remaining entries are argv.
    const thisProgram = args.length > 0 ? args[0]! : '';
    const argv = args.length > 1 ? args.slice(1) : [];
    const wasmUrl = glueUrl.replace(/\.js$/, '.wasm');

    // Fire-and-forget: the async function captures connId for cleanup
    // on failure.  On success, launchClient binds the Module to the
    // pre-allocated Connection and drains deferred Exposes.
    const launchPromise = this.launchClient({
      glueUrl,
      wasmUrl,
      arguments: argv,
      thisProgram,
    });
    launchPromise
      .then(() => {
        // launchClient already cleared pendingLaunch; pendingPosixSpawnConnId
        // was consumed by open() during the child's XOpenDisplay.  If
        // something went wrong and it's still set, clear it now.
        this.pendingPosixSpawnConnId = null;
      })
      .catch((err) => {
        this.pendingPosixSpawnConnId = null;
        this.close(connId);
        console.error('[em-x11] posix_spawn failed:', err);
      });

    return connId;
  }

  open(rawModule: ModuleCcallSurface): { connId: number; xidBase: number; xidMask: number } {
    let connId: number;
    if (this.pendingPosixSpawnConnId !== null) {
      connId = this.pendingPosixSpawnConnId;
      this.pendingPosixSpawnConnId = null;
    } else {
      connId = ++this.nextConnId;
    }
    const xidBase = connId * XID_PER_CONN;
    const xidMask = XID_MASK;
    this.connections.set(connId, {
      connId,
      xidBase,
      xidMask,
      module: this.defaultModule ?? rawModule,
      ownedWindows: new Set(),
    });

    /* Side-module path (Pyodide dlopen): the EM_JS bridges in bridges.c
     * read Module['emX11Host'] on every call, but `Module` in a side
     * module is the side module's own scope — the global Module that
     * attachToBridge() writes to is a different object. XOpenDisplay
     * passes us the side module's Module as `rawModule`; set the Host
     * on it so every subsequent bridge call from this connection finds
     * the Host without reaching for the global scope. */
    (rawModule as unknown as Record<string, unknown>)['emX11Host'] = this.host;

    /* Push the browser-resolved keyboard layout into the client's
     * keysym_table before its first KeyPress. Mirrors what launchClient
     * and bindModule do for the static-link / explicit-bind paths.
     * Fire-and-forget: the Host constructor already started the fetch,
     * so the Promise is typically already resolved by now. */
    void this.host.keyboardLayout.applyToModule(rawModule);

    /* This call is the launch handshake for a client loaded through
     * launchClient. Settle now: main() is live and has an open display,
     * which is everything Process.ready promises. Waiting for the
     * Emscripten factory would never settle for an event-loop app. */
    if (this.pendingLaunch && !this.pendingLaunch.settled) {
      this.pendingLaunch.connId = connId;
      this.completeLaunch(
        this.pendingLaunch,
        rawModule as unknown as EmscriptenModule,
      );
    }

    return { connId, xidBase, xidMask };
  }

  close(connId: number): void {
    const conn = this.connections.get(connId);
    if (!conn) return;
    /* A client can die between the two passes that draw and erase an
     * XOR rubber band (twm killed mid-drag, lost ButtonRelease, crash).
     * The overlay is screen state, not window state, so destroyWindow
     * below would leave it behind. Drop it before teardown. */
    this.host.renderer.clearXorOverlay();
    /* Drop input-routing slots that point at this conn's Module BEFORE
     * we tear down its windows. The active pointer grab (a WM menu
     * commonly holds one), implicit drag grab, and focus pointers can
     * all be cached as Module references inside InputBridge; without
     * eviction here, the next motion / key event would ccall into
     * unloaded wasm code and the canvas would appear frozen even though
     * a fresh wasm has already booted (F_RESTART respawn). */
    this.host.devices.forgetConnection(conn.module);
    for (const winId of conn.ownedWindows) {
      /* Push DestroyNotify to each connection that selected
       * StructureNotifyMask on this window (including WMs that
       * set the mask via XChangeWindowAttributes). */
      for (const subConnId of this.host.events.getSubscribersForMask(winId, StructureNotifyMask)) {
        if (subConnId === connId) continue;
        const subConn = this.connections.get(subConnId);
        if (!subConn?.module) continue;
        subConn.module.ccall(
          'em_x11_push_destroy_notify',
          null,
          ['number', 'number'],
          [winId, winId],
        );
      }
      /* Push DestroyNotify to the parent window's
       * SubstructureNotifyMask subscribers. */
      const parent = this.host.renderer.parentOf(winId);
      if (parent === 0 || parent === undefined) continue;
      for (const subConnId of this.host.events.getSubscribersForMask(parent, SubstructureNotifyMask)) {
        if (subConnId === connId) continue;
        const subConn = this.connections.get(subConnId);
        if (!subConn?.module) continue;
        subConn.module.ccall(
          'em_x11_push_destroy_notify',
          null,
          ['number', 'number'],
          [winId, parent],
        );
      }
    }
    /* Drop every window this connection owned. Renderer cleans up
     * its side; windowToConn, subscriptions, and override_redirect
     * drop their entries. Pixmaps/atoms still live in their global
     * tables -- a future sweep will collect those too.
     *
     * Reparent foreign children first: a WM (twm) reparenting a client
     * into a frame this conn owns leaves the foreign client with
     * parent === <our id>. Without rehoming, destroyWindow leaves the
     * child's renderer entry pointing at a parent that no longer exists,
     * absOrigin walks into a None, and hover/clicks hit at root-relative
     * coords. Move them to root so they remain reachable until their
     * own conn issues XDestroyWindow / XCloseDisplay. */
    const rootId = this.host.window.getRootWindow();
    const ownedSet = conn.ownedWindows;
    for (const [childId, win] of this.host.renderer.windows) {
      if (!ownedSet.has(win.parent)) continue;
      const childConn = this.windowToConn.get(childId);
      if (childConn === undefined || childConn === connId) continue;
      this.host.renderer.reparentWindow(childId, rootId, win.x, win.y);
    }
    for (const winId of conn.ownedWindows) {
      this.host.renderer.destroyWindow(winId);
      this.windowToConn.delete(winId);
      this.host.events.forgetWindow(winId);
      this.host.window.forgetWindow(winId);
      this.host.property.deleteAllForWindow(winId);
    }
    this.host.events.forgetConnection(connId);
    this.pendingExposes.delete(connId);
    this.connections.delete(connId);
    /* Force a synchronous compose so the canvas reflects destroyed
     * windows immediately. The deferred rAF scheduled by markDirty
     * inside destroyWindow may not fire when the wasm module exits
     * on the main thread (standalone demo path). */
    this.host.renderer.composeNow();
  }

  /* -- accessors used by sibling managers -------------------------------- */

  get(connId: number): Connection | undefined {
    return this.connections.get(connId);
  }

  /** Owning connection id for a window, or undefined if untracked. */
  connOf(winId: number): number | undefined {
    return this.windowToConn.get(winId);
  }

  /** Iterator over all live connections. Used by InputBridge to find a
   *  fallback module for events on Host-owned (root) windows. */
  values(): IterableIterator<Connection> {
    return this.connections.values();
  }

  /** WindowManager.onCreate calls this to attach a new XID to its
   *  owning connection. Includes the windowToConn back-pointer used
   *  for routing inbound events / Exposes by ownership. */
  recordOwnership(connId: number, winId: number): void {
    const conn = this.connections.get(connId);
    if (conn) {
      conn.ownedWindows.add(winId);
      this.windowToConn.set(winId, connId);
    }
  }

  /** WindowManager.onDestroy: remove the (winId -> connId) mapping
   *  and the conn's ownedWindows entry, but DON'T touch render state
   *  here -- the caller handles renderer.destroyWindow. */
  dropOwnership(winId: number): void {
    const connId = this.windowToConn.get(winId);
    if (connId !== undefined) {
      const conn = this.connections.get(connId);
      conn?.ownedWindows.delete(winId);
      this.windowToConn.delete(winId);
    }
  }

  /** Special-case binding for windows the Host itself owns (root). The
   *  Host conn is `0`, which is reserved -- no real client can ever
   *  open() into that slot since nextConnId starts at 1. */
  bindWindowToConn(winId: number, connId: number): void {
    this.windowToConn.set(winId, connId);
  }

  /** Park an Expose to be sent to the connection's module once
   *  launchClient binds it. Called from EventDispatcher when the
   *  owner's Module isn't installed yet. */
  deferExpose(ownerConnId: number, winId: number): void {
    let pending = this.pendingExposes.get(ownerConnId);
    if (!pending) {
      pending = new Set();
      this.pendingExposes.set(ownerConnId, pending);
    }
    pending.add(winId);
  }

  /** Pyodide / dlopen path: bind an already-loaded EmscriptenModule to
   *  a connection. Unlike launchClient, the Host did not load this wasm;
   *  Pyodide did, and we just hand its Module over. Caller is expected
   *  to invoke this AFTER the em-x11 side modules are dlopen'd but BEFORE
   *  any code that calls XOpenDisplay (e.g. _tkinter.create with wantTk=1).
   *
   *  If `connId` is omitted we bind the most-recently-opened connection
   *  (single-client common case). Drains any deferred Exposes the same
   *  way launchClient does, so widgets that mapped before the Module
   *  was bound still receive their first paint. */
  bindModule(module: ModuleCcallSurface, connId?: number): number {
    let id = connId;
    if (id === undefined) {
      if (this.nextConnId === 0) {
        throw new Error('em-x11: bindModule called before any XOpenDisplay');
      }
      id = this.nextConnId;
      // No explicit connId → caller is the "single-Module hosts many
      // displays" case (Pyodide / dlopen). Set default so future opens
      // pick up this surface automatically.
      this.defaultModule = module;
    }
    const conn = this.connections.get(id);
    if (!conn) {
      throw new Error(`em-x11: bindModule: no connection with id ${id}`);
    }
    conn.module = module;
    /* Mirror the launchClient path: push the layout-resolved keymap
     * into the just-bound module so XkbGetMap reports the user's
     * keyboard, not US QWERTY. Safe under Pyodide's side-module
     * loader too -- em_x11_install_keysym is a normal exported wasm
     * function. */
    void this.host.keyboardLayout.applyToModule(module);
    const deferred = this.pendingExposes.get(id);
    if (deferred) {
      for (const winId of deferred) {
        this.host.events.pushExposeForWindow(winId, module);
      }
      this.pendingExposes.delete(id);
    }
    return id;
  }

  /** Pyodide pre-bind: stash the Module as the default for any future
   *  XOpenDisplay, BEFORE any connection exists. Use this when a single
   *  wasm Module will host the very first XOpenDisplay (e.g. when going
   *  straight to `tkinter.Tk()` rather than calling `_tkinter.create`
   *  manually first). After the first open, future connections from
   *  the same Module also inherit defaultModule. Idempotent.
   *
   *  Without this, you'd need an XOpenDisplay-first-then-bindModule
   *  dance that requires an already-opened display, which forces a
   *  redundant `_tkinter.create` step and produces TWO Tk roots --
   *  one of which (typically tkinter.Tk's 200x200 default) ends up
   *  obscuring the other. */
  setDefaultModule(module: ModuleCcallSurface): void {
    this.defaultModule = module;
  }
}
