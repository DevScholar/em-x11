/**
 * em.display — public surface for the canvas, root window, and input
 * injection.
 *
 * `display.inject.*` is the documented replacement for the older
 * `host.devices.push*` reach-through. Worker-mode hosts (pyodide-tk)
 * relay raw DOM events from the main thread and call these methods
 * inside the worker; ordinary DOM-mode demos don't need to call inject
 * at all (the InputBridge attaches its own listeners).
 */

import type { Host } from '../host/index.js';
import type { ModuleCcallSurface } from '../host/connection.js';
import type {
  EmX11Display,
  EmX11Keyboard,
  EmX11KeyboardLock,
  EventLoopWake,
  InjectKeyEvent,
  InjectMouseEvent,
  InjectWheelEvent,
} from './types.js';

/** Yield to the browser. setTimeout is available in a Worker, which is
 *  where the non-JSPI hosts run, and it does not depend on rAF. A fresh
 *  Promise per call keeps the continuation on a macrotask instead of a
 *  microtask checkpoint, so queued input work gets a turn. */
function yieldToBrowser(): Promise<void> {
  return new Promise((resolve) => setTimeout(resolve, 1));
}

class KeyboardNamespace implements EmX11Keyboard {
  readonly lock: EmX11KeyboardLock;
  constructor(private readonly host: Host) {
    this.lock = {
      enable: (opts) => this.host.keyboardLock.enable(opts ?? {}),
      disable: () => this.host.keyboardLock.disable(),
      isAvailable: () => this.host.keyboardLock.isAvailable(),
      isLocked: () => this.host.keyboardLock.isLocked(),
    };
  }
  async getLayoutMap(forceRefresh?: boolean): Promise<Map<string, string>> {
    if (forceRefresh) this.host.keyboardLayout.invalidate();
    return this.host.keyboardLayout.getLabels();
  }
}

export class DisplayNamespace implements EmX11Display {
  readonly keyboard: EmX11Keyboard;
  constructor(private readonly host: Host) {
    this.keyboard = new KeyboardNamespace(host);
  }

  readonly inject = {
    mouseDown: (e: InjectMouseEvent) => this.host.devices.pushMouseDown(e),
    mouseUp: (e: InjectMouseEvent) => this.host.devices.pushMouseUp(e),
    mouseMove: (e: Omit<InjectMouseEvent, 'button'>) =>
      this.host.devices.pushMouseMove(e),
    keyDown: (e: InjectKeyEvent) =>
      this.host.devices.pushKeyDown({ ...e, hasFocus: e.hasFocus ?? true }),
    keyUp: (e: InjectKeyEvent) =>
      this.host.devices.pushKeyUp({ ...e, hasFocus: e.hasFocus ?? true }),
    setPointer: (x: number, y: number) => this.host.devices.setPointer(x, y),
    textKey: (text: string) => this.host.devices.pushTextKey(text),
    wheel: (e: InjectWheelEvent) => this.host.devices.pushWheel(e),
  };

  installEventLoopWake(wake: EventLoopWake | null): void {
    this.host.installEventLoopWake(wake);
  }

  get canvas(): HTMLCanvasElement | OffscreenCanvas {
    return this.host.canvas.surface;
  }

  get width(): number {
    return this.host.canvas.cssWidth;
  }

  get height(): number {
    return this.host.canvas.cssHeight;
  }

  /** Resize this instance's X screen and canvas together. Other
   *  EmX11 instances on the page keep their own size. Clients of this
   *  Host that subscribe receive a root ConfigureNotify plus an
   *  RRScreenChangeNotify, and a client blocked in poll() wakes and
   *  re-probes with the new size. */
  resize(width: number, height: number): void {
    this.host.resizeScreen(width, height);
  }

  get rootWindowId(): number {
    return this.host.getRootWindow();
  }

  waitForSubstructureRedirect(winId: number, timeoutMs?: number): Promise<number> {
    return this.host.waitForSubstructureRedirect(winId, timeoutMs);
  }

  /** Poll em_x11_pump_step until an event is queued. See EmX11Display
   *  for the contract. The first connection with a bound Module is the
   *  target unless connId names one; single-client hosts have exactly
   *  one candidate. */
  async waitForEvents(timeoutMs = 0, connId?: number): Promise<boolean> {
    const target = this.moduleFor(connId);
    if (!target) return false;
    const deadline = timeoutMs > 0 ? Date.now() + timeoutMs : null;
    for (;;) {
      const queued = target.ccall('em_x11_pump_step', 'number', [], []);
      if (Number(queued) > 0) return true;
      if (deadline !== null && Date.now() >= deadline) return false;
      await yieldToBrowser();
    }
  }

  private moduleFor(connId?: number): ModuleCcallSurface | null {
    if (connId !== undefined) {
      return this.host.connection.get(connId)?.module ?? null;
    }
    for (const conn of this.host.connection.values()) {
      if (conn.module) return conn.module;
    }
    return null;
  }

  /** Await a dialog window's destruction. See EmX11Display.
   *
   *  A zero-timeout call is used first because it never suspends. Its
   *  return shape tells us whether the module wrapped the entry with
   *  WebAssembly.promising: a wrapped export always hands back a
   *  Promise, an unwrapped one a number. Without that check a blocking
   *  call in an unwrapped build would trap instead of falling back. */
  async waitForDialog(
    windowId: number,
    timeoutMs = 0,
    connId?: number,
  ): Promise<boolean> {
    const target = this.moduleFor(connId);
    if (!target) return false;

    const probeOnce = (): unknown =>
      target.ccall(
        'em_x11_wait_for_window_gone',
        'number',
        ['number', 'number'],
        [windowId, 0],
      );

    const probe = probeOnce();
    const isPromising = typeof (probe as { then?: unknown })?.then === 'function';
    if (Number(await probe) === 1) return true;

    if (isPromising) {
      const wait = timeoutMs > 0 ? timeoutMs : -1;
      const gone = await target.ccall(
        'em_x11_wait_for_window_gone',
        'number',
        ['number', 'number'],
        [windowId, wait],
      );
      return Number(gone) === 1;
    }

    /* Polling build, or a module that never wrapped the entry. */
    const deadline = timeoutMs > 0 ? Date.now() + timeoutMs : null;
    for (;;) {
      if (Number(await probeOnce()) === 1) return true;
      if (deadline !== null && Date.now() >= deadline) return false;
      await yieldToBrowser();
    }
  }
}
