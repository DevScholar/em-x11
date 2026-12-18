/**
 * pyodide-tk example harness.
 *
 * Each example under examples/<name>/ does basically the same thing: stand up
 * a canvas + log, spawn the worker, transfer OffscreenCanvas, relay
 * mouse + keyboard. The only thing that changes between examples is the
 * Python source. So we extract the wiring into runDemo() and let each
 * example's boot.ts shrink to a one-liner.
 *
 * runDemo returns a `DemoHandle` with a `stop()` method. Vite HMR and
 * SPA navigation should call it to terminate the worker and detach the
 * window-level mouse/keyboard listeners; without it, repeated invokes
 * accumulate workers (each pumping Tcl forever) and zombie listeners.
 */

import { keyEventToKeysym, keyEventToKeycode, modifiersFromEvent } from '@emX11/runtime/keymap.js';
import { createDomTextInputBridge } from '@emX11/index.js';
import type {
  WorkerInboundMessage,
  WorkerOutboundMessage,
  PollLossMessage,
} from './worker-protocol.js';

export interface RunDemoOptions {
  /** Python source executed once after _tkinter loads. Standard desktop
   *  tkinter / turtle code -- typically ending in `root.mainloop()` or
   *  `turtle.done()`. The worker's drain helper looks at
   *  `tkinter._default_root`, so the demo doesn't need to expose anything. */
  pythonCode: string;
  /** <canvas> element the worker should paint into (transferred as
   *  OffscreenCanvas). Caller owns the element; register it via
   *  `pyodide.canvas.setCanvas2D()` in the worker realm to follow
   *  Pyodide's official canvas API. */
  canvas: HTMLCanvasElement;
  /** id of the <div> that receives status / error log lines. */
  logId?: string;
}

export interface DemoHandle {
  /** Terminate the worker and detach all main-thread listeners. Safe to
   *  call more than once. */
  stop(): void;
  /** Underlying worker, exposed for advanced examples that want to post
   *  custom messages. Do not use to add listeners -- they won't be
   *  cleaned up by stop(). */
  worker: Worker;
}

/* Latest poll byte loss reading. The page mirrors it into the panel
 * below and onto globalThis for a driver that wants the raw numbers. */
interface PollLossState {
  bytes: number;
  micros: number;
  maxMicros: number;
  samples: number;
  resets: number;
  at: number;
}

/* Build the panel that reports the side module's poll byte loss. A side
 * module links no read wrapper, so a readiness probe drops the byte it
 * consumed; the library counts every drop and the probe time. Showing
 * the counters next to the canvas makes the loss observable while a
 * dialog is open, and the reset control starts a measurement window. */
function buildPollLossPanel(
  send: (msg: WorkerInboundMessage) => void,
): void {
  const panel = document.createElement('section');
  panel.id = 'poll-loss';
  panel.setAttribute('aria-label', 'Poll byte loss');

  const title = document.createElement('h2');
  title.textContent = 'Poll byte loss';
  panel.appendChild(title);

  const detail = document.createElement('p');
  detail.id = 'poll-loss-detail';
  detail.textContent = 'waiting for the first sample';
  panel.appendChild(detail);

  const button = document.createElement('button');
  button.id = 'poll-loss-reset';
  button.type = 'button';
  button.textContent = 'Reset counters';
  button.addEventListener('click', () => send({ type: 'pollLossReset' }));
  panel.appendChild(button);

  const field = (id: string): HTMLElement => {
    const value = document.createElement('span');
    value.id = id;
    value.textContent = '0';
    return value;
  };
  const bytes = field('poll-loss-bytes');
  const total = field('poll-loss-total');
  const worst = field('poll-loss-max');
  const samples = field('poll-loss-samples');
  detail.append(
    'dropped ', bytes, ' bytes, probe time ', total, ' us, worst ', worst,
    ' us, samples ', samples,
  );

  const canvas = document.getElementById('canvas');
  if (canvas && canvas.parentNode === document.body) {
    document.body.insertBefore(panel, canvas);
  } else {
    document.body.appendChild(panel);
  }
}

function applyPollLoss(
  msg: PollLossMessage,
  state: PollLossState,
): void {
  state.bytes = msg.bytes;
  state.micros = msg.micros;
  state.maxMicros = msg.maxMicros;
  state.samples = msg.sample;
  state.at = performance.now();
  if (msg.reset) state.resets += 1;
  const set = (id: string, text: string): void => {
    const node = document.getElementById(id);
    if (node) node.textContent = text;
  };
  set('poll-loss-bytes', String(msg.bytes));
  set('poll-loss-total', msg.micros.toFixed(1));
  set('poll-loss-max', msg.maxMicros.toFixed(1));
  set('poll-loss-samples', String(msg.sample));
}

export function runDemo(opts: RunDemoOptions): DemoHandle {
  const logId = opts.logId ?? 'log';

  const log = document.getElementById(logId);
  const canvas = opts.canvas;
  if (!log) throw new Error(`runDemo: missing #${logId}`);
  if (!canvas.transferControlToOffscreen) {
    throw new Error('OffscreenCanvas unsupported -- pyodide-tk requires a modern browser');
  }

  function note(...parts: unknown[]): void {
    const line = parts
      .map((p) => (typeof p === 'string' ? p : JSON.stringify(p)))
      .join(' ');
    log!.textContent += `\n${line}`;
    // eslint-disable-next-line no-console
    console.log('[pyodide-tk]', ...parts);
  }

  const surface = canvas.transferControlToOffscreen();

  const pollLoss: PollLossState = {
    bytes: 0, micros: 0, maxMicros: 0, samples: 0, resets: 0, at: 0,
  };
  (globalThis as Record<string, unknown>).__pyodideTkPollLoss = pollLoss;
  buildPollLossPanel((msg) => send(msg));

  const worker = new Worker(new URL('./worker.ts', import.meta.url), {
    type: 'module',
    name: 'pyodide-tk',
  });

  /* AbortController bundles every addEventListener({signal}) call so a
   * single abort() cleans up window-level mouse/key listeners + the
   * canvas listeners + the worker message/error listeners. Without
   * this, HMR-driven re-invokes leak listeners and the old worker
   * keeps pumping Tcl in the background. */
  const ac = new AbortController();
  const { signal } = ac;
  let sampleTimer = 0;
  let stopped = false;
  function stop(): void {
    if (stopped) return;
    stopped = true;
    if (sampleTimer) clearInterval(sampleTimer);
    ac.abort();
    worker.terminate();
  }

  /* IME bridge: the worker runs em-x11 in a realm without a DOM, so
   * XSetICFocus / Tk_SetCaretPos can't anchor an OS IME by themselves.
   * Main owns a hidden <textarea>; the worker posts setFocus/setSpot/
   * positionHint over and we apply them here. Composed / pasted text
   * goes the other way as a `textKey` message the worker forwards to
   * emX11.display.inject.textKey.
   *
   * Preedit callbacks: compositionstart/update/end from the textarea
   * are forwarded to the worker so Tk's inline-preedit callbacks
   * (XIMPreeditCallbacks style) render composing text at the caret. */
  const ime = createDomTextInputBridge({
    canvas,
    rootWidth: canvas.width,
    rootHeight: canvas.height,
    onText: (text) => send({ type: 'textKey', text }),
    onPreeditStart: () => send({ type: 'imePreeditStart' }),
    onPreeditDraw: (text, caret, chgFirst, chgLength) =>
      send({ type: 'imePreeditDraw', text, caret, chgFirst, chgLength }),
    onPreeditDone: () => send({ type: 'imePreeditDone' }),
  });

  worker.addEventListener('message', (ev: MessageEvent<WorkerOutboundMessage>) => {
    const msg = ev.data;
    switch (msg.type) {
      case 'log': note(msg.line); break;
      case 'ready': note('worker ready'); break;
      case 'error': note('worker ERROR:', msg.message); break;
      case 'imeFocus':
        ime.setFocus(msg.window);
        break;
      case 'imeClearFocus':
        ime.clearFocus();
        break;
      case 'imeSpot':
        /* Window-local caret pixels -- positionHint below carries the
         * root-relative version that the IME actually anchors on, so we
         * don't act on this. Kept in the union for diagnostics; intentionally
         * a no-op. */
        break;
      case 'imePositionHint':
        ime.applyPosition(msg.absX, msg.absY);
        break;
      case 'clipboardWrite': {
        /* Tk copied bytes via XSetSelectionOwner(CLIPBOARD); libem_x11's
         * write bridge forwarded them here because the worker can't
         * reliably call navigator.clipboard.writeText. The DOM main
         * thread holds the permission. */
        const text = new TextDecoder('utf-8').decode(msg.bytes);
        navigator.clipboard?.writeText(text).catch((err) => {
          note('clipboard write failed:', String(err));
        });
        break;
      }
      case 'cursorChange':
        canvas.style.cursor = msg.css;
        break;
      case 'demoState': {
        /* Demo-owned state channel: last payload stays on the page so a
         * driver can read it without subscribing first, and the event
         * lets a listener react to each update. */
        const scope = globalThis as Record<string, unknown>;
        scope.__pyodideTkDemoState = msg.json;
        globalThis.dispatchEvent(new CustomEvent('pyodide-tk-demo-state', { detail: msg.json }));
        break;
      }
      case 'pollLoss':
        applyPollLoss(msg, pollLoss);
        break;
    }
  }, { signal });

  /* worker.onerror catches uncaught throws in the worker script itself
   * (syntax errors, top-level rejections that escape boot's catch,
   * postMessage with a non-cloneable value). Without this, all the
   * user sees is silence; the worker stays alive but does nothing.
   * messageerror covers the rarer case of a structured-clone failure
   * on inbound postMessage. */
  worker.addEventListener('error', (e: ErrorEvent) => {
    note('worker script error:', e.message || e.filename, `(line ${e.lineno})`);
  }, { signal });
  worker.addEventListener('messageerror', () => {
    note('worker messageerror: a postMessage payload failed structured clone');
  }, { signal });

  const initMsg: WorkerInboundMessage = {
    type: 'init',
    surface,
    width: canvas.width,
    height: canvas.height,
    demoCode: opts.pythonCode,
  };
  worker.postMessage(initMsg, [surface]);

  /* Sample the counters while the page is up. The last reading stays
   * on screen while a dialog holds the worker, so the panel keeps
   * showing what the side module recorded before the suspension. */
  sampleTimer = window.setInterval(() => {
    if (!stopped) send({ type: 'pollLossSample' });
  }, 250);

  // --- input relay --------------------------------------------------------

  function send(msg: WorkerInboundMessage): void {
    if (stopped) return;
    worker.postMessage(msg);
  }

  function cssPoint(e: MouseEvent): { x: number; y: number } {
    const rect = canvas!.getBoundingClientRect();
    /* Scale CSS coords back into the canvas's internal coordinate
     * space. The shared style.css renders the demo canvas at a fixed
     * 1024x768 CSS box regardless of the canvas's `width`/`height`
     * attributes, so a demo with a 640x360 backing buffer gets its
     * clicks landing at the wrong widget without this transform.
     * Guard against zero-size rects (collapsed layout during HMR). */
    const sx = rect.width > 0 ? canvas!.width / rect.width : 1;
    const sy = rect.height > 0 ? canvas!.height / rect.height : 1;
    return {
      x: ((e.clientX - rect.left) * sx) | 0,
      y: ((e.clientY - rect.top) * sy) | 0,
    };
  }

  canvas.addEventListener('mousedown', (e) => {
    /* If the IME bridge's hidden textarea currently holds DOM focus,
     * the OS IME has anchored its per-element state (Chinese mode,
     * candidate window) to it. Browser default mousedown would focus
     * the canvas (tabIndex=0), blurring the textarea -- and on Windows
     * a subsequent .focus() restores DOM focus but resets the IME to
     * default English. preventDefault keeps the textarea focused so
     * the second click on the same Tk Entry/Text widget preserves IME
     * state. Otherwise focus the canvas as before so plain key routing
     * works for non-text examples. */
    if (document.activeElement instanceof HTMLTextAreaElement) {
      e.preventDefault();
    } else {
      canvas.focus();
    }
    const { x, y } = cssPoint(e);
    send({
      type: 'mousedown', x, y,
      button: e.button + 1,
      modifiers: modifiersFromEvent(e),
    });
  }, { signal });

  // mouseup/mousemove on window so a release outside the canvas during
  // a drag still reaches the C-side implicit grab.
  window.addEventListener('mouseup', (e) => {
    const { x, y } = cssPoint(e);
    send({
      type: 'mouseup', x, y,
      button: e.button + 1,
      modifiers: modifiersFromEvent(e),
    });
  }, { signal });

  window.addEventListener('mousemove', (e) => {
    const { x, y } = cssPoint(e);
    send({
      type: 'mousemove', x, y,
      modifiers: modifiersFromEvent(e),
    });
  }, { signal });

  canvas.addEventListener('wheel', (e) => {
    e.preventDefault();
    const { x, y } = cssPoint(e);
    send({
      type: 'wheel', x, y,
      deltaY: (e as WheelEvent).deltaY,
      modifiers: modifiersFromEvent(e),
    });
  }, { signal, passive: false });

  canvas.addEventListener('contextmenu', (e) => e.preventDefault(), { signal });

  // Keyboard-focusable so KeyboardEvents have a meaningful activeElement.
  canvas.tabIndex = 0;

  window.addEventListener('keydown', (e) => relayKey('keydown', e), { signal });
  window.addEventListener('keyup',   (e) => relayKey('keyup',   e), { signal });

  /* Clipboard read staging: ahead of every paste-equivalent gesture
   * (Ctrl+V / Cmd+V / Shift+Insert keydown, or a document `paste`),
   * fetch the OS clipboard bytes on the main thread (where the
   * navigator.clipboard permission lives) and post them to the worker
   * BEFORE the keydown forwards. libem_x11's
   * em_x11_js_clipboard_read_begin / _fetch in the worker realm then
   * find data when Tk's XConvertSelection synchronously asks for it.
   *
   * Document `paste` carries the bytes inline via ClipboardEvent
   * (no permission prompt), so we forward those whenever they fire.
   * Ctrl+V via keydown needs an async readText(); we forward the
   * key only after the stage message has been queued so the order
   * is preserved by the worker's message handler. */
  document.addEventListener('paste', (ev) => {
    const text = (ev as ClipboardEvent).clipboardData?.getData('text/plain');
    if (typeof text === 'string') {
      worker.postMessage({
        type: 'clipboardStage',
        bytes: new TextEncoder().encode(text),
      });
    }
  }, { signal });

  function relayKey(type: 'keydown' | 'keyup', e: KeyboardEvent): void {
    const keysym = keyEventToKeysym(e);
    const keycode = keyEventToKeycode(e);
    if (keysym === 0 && keycode === 0) return;
    /* Either the canvas itself or the IME bridge's hidden textarea
     * counts as "focused on the X surface" for keyboard routing. The
     * textarea steals DOM focus only while a Tk entry/text widget is
     * focused (XSetICFocus -> imeFocus), which is exactly when we
     * want to keep delivering keys to the worker. */
    const active = document.activeElement;
    const hasFocus = active === canvas || (active instanceof HTMLTextAreaElement);
    if (hasFocus) e.preventDefault();
    /* IME composition: KeyboardEvent during composition carries
     * key='Process' / isComposing=true. The composed bytes arrive
     * later via the textarea's compositionend handler in the IME
     * bridge -> 'textKey' message, so drop the noisy keydown here. */
    if (e.isComposing || e.key === 'Process') return;
    /* event.key already reflects keyboard layout + Shift state ('a' vs
     * 'A'). Multi-codepoint keys (rare: "FunctionMenuItem", emoji
     * shortcuts) drop their text -- the keysym path stays. Mirrors
     * em-x11's main-thread keyboard handler in host/devices.ts. */
    const text = e.key.length === 1 ? e.key : '';
    /* Ctrl+V / Cmd+V / Shift+Insert: stage the clipboard bytes into
     * the worker BEFORE relaying the keydown. async readText() means
     * we have to defer the key forward; Tk processes the paste on its
     * next pump tick by which point the stage message is in the
     * worker queue ahead of the keydown. The dispatch fires
     * unconditionally on resolve OR reject so a denied permission
     * doesn't swallow the keystroke. Mirrors the main-thread DOM
     * path in em-x11/src/host/devices.ts. */
    if (type === 'keydown' && hasFocus && isPasteCombo(e) &&
        navigator.clipboard?.readText) {
      void navigator.clipboard.readText()
        .then((clip) => {
          worker.postMessage({
            type: 'clipboardStage',
            bytes: new TextEncoder().encode(clip),
          });
        })
        .catch(() => { /* permission denied -- no stage, key still goes */ })
        .finally(() => {
          send({ type, keysym, keycode, modifiers: modifiersFromEvent(e), hasFocus, text });
        });
      return;
    }
    send({ type, keysym, keycode, modifiers: modifiersFromEvent(e), hasFocus, text });
  }

  /** Ctrl+V / Cmd+V / Shift+Insert detector. KeyboardEvent.code is
   *  layout-independent for the V key; we accept either ctrl OR meta
   *  to cover Linux/Windows/macOS conventions. Mirrors the helper of
   *  the same name in em-x11/src/host/devices.ts. */
  function isPasteCombo(e: KeyboardEvent): boolean {
    if (e.code === 'KeyV' && (e.ctrlKey || e.metaKey)) return true;
    if (e.code === 'Insert' && e.shiftKey) return true;
    return false;
  }

  /* Vite HMR: when this module is replaced, tear down the previous run
   * so the new one isn't competing with a leftover worker. import.meta.hot
   * is only present in dev builds. */
  if (import.meta.hot) {
    import.meta.hot.dispose(() => stop());
  }

  note('main: worker spawned, canvas transferred');
  return { stop, worker };
}
