/**
 * Wire protocol between pyodide-tk's main thread and worker. All event
 * data is canvas-local and pre-translated -- the worker never has to
 * compute getBoundingClientRect or look up keysyms; main does that
 * before posting.
 */

export interface InitMessage {
  type: 'init';
  surface: OffscreenCanvas;
  width: number;
  height: number;
  /** Python source executed once after _tkinter loads. The worker's
   *  drain helper looks at `tkinter._default_root`, so the demo doesn't
   *  need to expose anything -- a plain `tkinter.Tk()` is enough. */
  demoCode: string;
}

/* --- Mouse relay: main → worker ---
 *
 * Discriminated by `type` so TS guarantees `button` only exists where
 * it's meaningful (down/up). A previous flat shape carried `button: 0`
 * on moves; the worker never used it but downstream consumers had to
 * remember that convention. The union also lets us drop the
 * `m.type === 'mousemove'` else-branch having to spell out an absent
 * button.
 */
export interface MouseDownRelay {
  type: 'mousedown';
  x: number;
  y: number;
  button: number;
  modifiers: number;
}
export interface MouseUpRelay {
  type: 'mouseup';
  x: number;
  y: number;
  button: number;
  modifiers: number;
}
export interface MouseMoveRelay {
  type: 'mousemove';
  x: number;
  y: number;
  modifiers: number;
}
export type MouseRelay = MouseDownRelay | MouseUpRelay | MouseMoveRelay;

export interface KeyRelay {
  type: 'keydown' | 'keyup';
  keysym: number;
  /** Physical key from KeyboardEvent.code mapped to evdev keycode.
   *  Stable across keyboard layouts; 0 for synthetic / unmapped keys. */
  keycode: number;
  modifiers: number;
  hasFocus: boolean;
  /** UTF-8 string the browser produced for this key (KeyboardEvent.key
   *  when length === 1). Empty for non-printable keys, modifiers, and
   *  multi-codepoint keys. Forwarded to em-x11's pushKey so
   *  Xutf8LookupString returns the typed bytes. */
  text: string;
}

/** main → worker: composed/pasted text from the main-thread textarea
 *  bridge. Worker passes it to emX11.display.inject.textKey, which
 *  fires a synthetic KeyPress/KeyRelease pair carrying the bytes. */
export interface WheelRelay {
  type: 'wheel';
  x: number;
  y: number;
  deltaY: number;
  modifiers: number;
}

export interface TextKeyRelay {
  type: 'textKey';
  text: string;
}

/* --- IME control: worker → main ---
 *
 * XSetICFocus / Tk_SetCaretPos commands the worker's TextInputOverlay
 * generates; main applies them to the hidden <textarea> so the OS IME
 * anchors near the X widget caret.
 *
 * Each tag carries only its own fields so demo-harness can drop the
 * `typeof msg.window === 'number'` guards that the previous
 * everything-optional shape required.
 *
 * positionHint carries root-relative caret pixels precomputed by the
 * host (window-tree origin + window-local spot). Main converts that
 * into viewport CSS pixels using the canvas's getBoundingClientRect.
 */
export interface ImeFocusMessage {
  type: 'imeFocus';
  window: number;
}
export interface ImeClearFocusMessage {
  type: 'imeClearFocus';
}
export interface ImeSpotMessage {
  type: 'imeSpot';
  window: number;
  /** Window-local X11 caret pixels. Kept for diagnostics; main mostly
   *  acts on positionHint instead. */
  spotX: number;
  spotY: number;
}
export interface ImePositionHintMessage {
  type: 'imePositionHint';
  absX: number;
  absY: number;
}
export type ImeControlMessage =
  | ImeFocusMessage
  | ImeClearFocusMessage
  | ImeSpotMessage
  | ImePositionHintMessage;

/** main → worker: pre-fetched clipboard bytes ahead of a Ctrl+V /
 *  Shift+Insert keydown or a document `paste` event. Worker stores them
 *  in `globalThis.__emX11ClipboardBytes` so libem_x11's synchronous
 *  em_x11_js_clipboard_read_{begin,fetch} bridges find data when Tk
 *  asks. See em-x11/src/host/devices.ts for the main-thread analogue
 *  in DOM mode. */
export interface ClipboardStageMessage {
  type: 'clipboardStage';
  /** UTF-8 bytes encoded from the OS clipboard string. Pass an empty
   *  array to clear a stale staged value (when read permission was
   *  denied or the user pressed a non-paste key after staging). */
  bytes: Uint8Array;
}

/** worker → main: Tk wrote to CLIPBOARD; main should mirror to the
 *  OS clipboard via navigator.clipboard.writeText(). The worker
 *  context can't reliably call writeText (no user activation crossing
 *  the boundary). */
export interface ClipboardWriteMessage {
  type: 'clipboardWrite';
  /** UTF-8 encoded text. main converts via TextDecoder before
   *  writeText. */
  bytes: Uint8Array;
}

/** worker → main: resolved CSS cursor keyword from em-x11's cursor
 *  inheritance walk. Sent on XDefineCursor / CWCursor change and on
 *  every mouse move (the resolved cursor may change as the pointer
 *  crosses windows). Main applies it to the visible canvas element. */
export interface CursorChangeMessage {
  type: 'cursorChange';
  css: string;
}

/* --- Preedit relay: main → worker ---
 *
 * compositionstart/update/end fire on the main-thread textarea owned by
 * createDomTextInputBridge.  Main forwards them here so the worker can
 * invoke Tk's inline-preedit callbacks (xim.c).  No `window` field:
 * the worker tracks the current XIM-focused window from its own
 * setFocus/clearFocus textInputRemote closures. */

export interface ImePreeditStartMessage {
  type: 'imePreeditStart';
}
export interface ImePreeditDrawMessage {
  type: 'imePreeditDraw';
  text: string;
  /** Cursor position within preedit string (UTF-16 code units from
   *  textarea.selectionStart). */
  caret: number;
  chgFirst: number;
  chgLength: number;
}
export interface ImePreeditDoneMessage {
  type: 'imePreeditDone';
}

/* --- Poll byte loss: main → worker ---
 *
 * The side modules link no read wrapper, so poll()'s readiness fallback
 * drops the byte it consumes. The library counts every drop and the
 * probe time, and the harness shows those counters in the page. Main
 * asks for a sample while it is on screen and sends a reset when the
 * user presses the reset control. */
export interface PollLossSampleMessage {
  type: 'pollLossSample';
}
export interface PollLossResetMessage {
  type: 'pollLossReset';
}

export type WorkerInboundMessage =
  | InitMessage
  | MouseRelay
  | KeyRelay
  | WheelRelay
  | TextKeyRelay
  | ClipboardStageMessage
  | ImePreeditStartMessage
  | ImePreeditDrawMessage
  | ImePreeditDoneMessage
  | PollLossSampleMessage
  | PollLossResetMessage;

export interface LogMessage { type: 'log'; line: string; }
export interface ReadyMessage { type: 'ready'; }
export interface ErrorMessage { type: 'error'; message: string; }
/** Demo code published a JSON string through `js.__pyodideTkPublish`.
 *  The harness keeps the last payload on `globalThis.__pyodideTkDemoState`
 *  and dispatches a `pyodide-tk-demo-state` event, so a demo can expose
 *  widget state to its page without inventing a per-demo channel. */
export interface DemoStateMessage { type: 'demoState'; json: string; }

/** worker → main: the poll byte loss counters of libem_x11_libc_override.
 *  `sample` increases with every report so the page can tell a fresh
 *  reading from a repeated one, and `reset` marks the reply to a reset
 *  request. */
export interface PollLossMessage {
  type: 'pollLoss';
  bytes: number;
  micros: number;
  maxMicros: number;
  sample: number;
  reset: boolean;
}

export type WorkerOutboundMessage =
  | LogMessage
  | ReadyMessage
  | ErrorMessage
  | ImeControlMessage
  | ClipboardWriteMessage
  | CursorChangeMessage
  | DemoStateMessage
  | PollLossMessage;
