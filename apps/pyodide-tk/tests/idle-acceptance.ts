/*
 * Headless driver for the IDLE acceptance.
 *
 * Boots examples/idle-acceptance/demo.py with a standard library archive
 * that carries idlelib, then waits for the IDLE window, clicks the OK
 * button of the About dialog and of the tkinter message box the demo
 * opens, and asserts that the Tk heartbeat advanced across both dialogs.
 *
 * The runner in run-idle-acceptance.mjs reads window.__idleAcceptance
 * when done. Results are also written to the page log.
 */

import { runDemo } from '../src/demo-harness.js';

interface Box {
  x: number;
  y: number;
  width: number;
  height: number;
}

interface DialogState {
  path: string;
  title: string;
  buttons: Record<string, Box>;
}

interface DemoState {
  stage: string;
  python: string;
  heartbeat: number;
  imports: Record<string, string>;
  window: (Box & { title: string; children: number }) | null;
  dialog: DialogState | null;
  messagebox: { returned: boolean } | null;
  dialog_heartbeat: number | null;
  returned_heartbeat: number | null;
  about: { closed: boolean } | null;
  about_heartbeat: number | null;
  about_returned_heartbeat: number | null;
  errors: string[];
}

type Results = {
  done: boolean;
  ok: boolean;
  lines: string[];
  results: { name: string; ok: boolean; detail: string }[];
  summary: string;
};

const lines: string[] = [];
const results: { name: string; ok: boolean; detail: string }[] = [];
const log = document.getElementById('log');
const status = document.getElementById('status');
const canvas = document.getElementById('canvas') as HTMLCanvasElement | null;
const globalScope = globalThis as unknown as Record<string, unknown>;

if (!canvas) throw new Error('driver: missing #canvas');

let frameCount = 0;
function countFrame(): void {
  frameCount += 1;
  globalScope.__idleFrames = frameCount;
  requestAnimationFrame(countFrame);
}
requestAnimationFrame(countFrame);

const saw = {
  idlelib: false,
  idlelibDetail: 'no import result',
  window: false,
  windowDetail: 'no Tk root reached the probe',
  dialog: false,
  dialogDetail: 'no Toplevel was open',
  boxClicked: false,
  returned: false,
  returnedDetail: 'no return value',
  heartbeat: false,
  heartbeatDetail: 'no heartbeat samples',
  aboutOpened: false,
  aboutOpenedDetail: 'the About dialog never appeared',
  aboutClicked: false,
  aboutClickedDetail: 'the About dialog Close button was never clicked',
  aboutClosed: false,
  aboutClosedDetail: 'the About dialog never closed',
  aboutHeartbeat: false,
  aboutHeartbeatDetail: 'no heartbeat samples around the About dialog',
  failedStage: false,
};

let started = false;
let lastDebugLog = 0;

function finished(): boolean {
  return Boolean(globalScope.__idleAcceptance);
}

function note(line: string): void {
  lines.push(line);
  if (log) log.textContent = `${log.textContent ?? ''}\n${line}`;
  // eslint-disable-next-line no-console
  console.log('[idle-acceptance]', line);
}

function check(name: string, ok: boolean, detail: string): void {
  results.push({ name, ok, detail });
  note(`${ok ? 'PASS' : 'FAIL'} ${name}: ${detail}`);
}

function clickBox(box: Box): void {
  const rect = canvas!.getBoundingClientRect();
  const scaleX = rect.width / canvas!.width;
  const scaleY = rect.height / canvas!.height;
  const clientX = rect.left + (box.x + box.width / 2) * scaleX;
  const clientY = rect.top + (box.y + box.height / 2) * scaleY;
  for (const type of ['mousedown', 'mouseup']) {
    canvas!.dispatchEvent(
      new MouseEvent(type, {
        bubbles: true,
        cancelable: true,
        clientX,
        clientY,
        button: 0,
      }),
    );
  }
  note(`clicked at canvas ${box.x + box.width / 2},${box.y + box.height / 2}`);
}

function finish(): void {
  if (finished()) return;
  check('idlelib importable', saw.idlelib, saw.idlelibDetail);
  check('IDLE window created', saw.window, saw.windowDetail);
  check('message box dialog opened', saw.dialog, saw.dialogDetail);
  check('message box dialog clicked', saw.boxClicked, saw.boxClicked ? 'clicked OK on the message box' : 'message box OK was never clicked');
  check('message box returned', saw.returned, saw.returnedDetail);
  check('heartbeat advanced across the message box', saw.heartbeat, saw.heartbeatDetail);
  check('About dialog opened', saw.aboutOpened, saw.aboutOpenedDetail);
  check('About dialog clicked', saw.aboutClicked, saw.aboutClickedDetail);
  check('About dialog closed', saw.aboutClosed, saw.aboutClosedDetail);
  check('heartbeat advanced across the About dialog', saw.aboutHeartbeat, saw.aboutHeartbeatDetail);
  const payload: Results = {
    done: true,
    ok: results.every((entry) => entry.ok),
    lines,
    results,
    summary: results
      .map((entry) => `${entry.ok ? 'PASS' : 'FAIL'} ${entry.name}`)
      .join(', '),
  };
  globalScope.__idleAcceptance = payload;
  note(`summary: ${payload.summary}`);
}

function parseState(): DemoState | null {
  const raw = globalScope.__pyodideTkDemoState;
  if (typeof raw !== 'string') return null;
  try {
    return JSON.parse(raw) as DemoState;
  } catch {
    return null;
  }
}

function poll(): void {
  const state = parseState();
  if (state) {
    globalScope.__idleStage = state.stage;
    globalScope.__idleDebug = state;
    if (state.stage.startsWith('messagebox') && !saw.boxClicked) {
      const now = Date.now();
      if (now - lastDebugLog > 3000) {
        lastDebugLog = now;
        note(`messagebox state ${JSON.stringify(state.dialog)} heartbeat ${state.heartbeat}`);
      }
    }
    if (state.stage === 'about' && !saw.aboutClicked) {
      const now = Date.now();
      if (now - lastDebugLog > 3000) {
        lastDebugLog = now;
        note(`about state ${JSON.stringify(state.dialog)} heartbeat ${state.heartbeat}`);
      }
    }
    if (state.imports.idlelib) {
      saw.idlelib = !state.imports.idlelib.startsWith('ModuleNotFound');
      saw.idlelibDetail = state.imports.idlelib;
    }
    if (state.window && !saw.window) {
      saw.window = true;
      saw.windowDetail =
        `${state.window.width}x${state.window.height}, title ` +
        `${state.window.title}, ${state.window.children} children`;
    }
    if (state.stage.startsWith('messagebox') && state.dialog && !saw.dialog) {
      saw.dialog = true;
      saw.dialogDetail = `${state.dialog.title} with buttons ${Object.keys(state.dialog.buttons).join(', ')}`;
    }
    if (
      state.stage.startsWith('messagebox') &&
      state.dialog?.buttons.ok &&
      state.dialog.buttons.ok.width > 4 &&
      state.dialog.buttons.ok.height > 4 &&
      !saw.boxClicked
    ) {
      globalScope.__idleDialog = true;
      if (globalScope.__idleDialogClicked === true) {
        clickBox(state.dialog.buttons.ok);
        saw.boxClicked = true;
      } else {
        /* Give the runner one polling turn to capture the open dialog. */
        globalScope.__idleDialogClicked = true;
      }
    }
    if (state.stage === 'about' && state.dialog) {
      if (!saw.aboutOpened) {
        saw.aboutOpened = true;
        saw.aboutOpenedDetail =
          `${state.dialog.title} with buttons ` +
          `${Object.keys(state.dialog.buttons).join(', ')}`;
      }
      const close = state.dialog.buttons.close;
      if (close && close.width > 4 && close.height > 4 && !saw.aboutClicked) {
        globalScope.__idleAbout = true;
        if (globalScope.__idleAboutClicked === true) {
          clickBox(close);
          saw.aboutClicked = true;
          saw.aboutClickedDetail = 'clicked Close on the About dialog';
        } else {
          /* Give the runner one polling turn to capture the open dialog. */
          globalScope.__idleAboutClicked = true;
        }
      }
    }
    if (state.messagebox && typeof state.messagebox.returned === 'boolean') {
      saw.returned = true;
      saw.returnedDetail = `askokcancel returned ${state.messagebox.returned}`;
      if (status) {
        status.textContent =
          `${saw.returnedDetail}, heartbeat ` +
          `${state.dialog_heartbeat} -> ${state.returned_heartbeat}`;
      }
    }
    if (
      typeof state.dialog_heartbeat === 'number' &&
      typeof state.returned_heartbeat === 'number'
    ) {
      saw.heartbeat = state.returned_heartbeat > state.dialog_heartbeat;
      saw.heartbeatDetail =
        `${state.dialog_heartbeat} -> ${state.returned_heartbeat}, ` +
        `page frames ${frameCount}`;
    }
    if (state.about && state.about.closed) {
      saw.aboutClosed = true;
      saw.aboutClosedDetail = 'the About dialog was destroyed';
    }
    if (
      typeof state.about_heartbeat === 'number' &&
      typeof state.about_returned_heartbeat === 'number'
    ) {
      saw.aboutHeartbeat = state.about_returned_heartbeat > state.about_heartbeat;
      saw.aboutHeartbeatDetail =
        `${state.about_heartbeat} -> ${state.about_returned_heartbeat}, ` +
        `page frames ${frameCount}`;
      if (status && saw.aboutClosed) {
        status.textContent =
          `${saw.returnedDetail}, About heartbeat ` +
          `${state.about_heartbeat} -> ${state.about_returned_heartbeat}`;
      }
    }
    for (const error of state.errors) note(`demo error: ${error}`);
    if (
      (state.stage === 'about-returned' ||
        state.stage === 'failed' ||
        state.stage === 'idle-exited') &&
      !finished()
    ) {
      if (state.stage !== 'about-returned') note(`demo stopped at ${state.stage}`);
      finish();
      return;
    }
  }
  setTimeout(poll, 200);
}

async function boot(): Promise<void> {
  if (started) return;
  started = true;
  /* `?mode=default` runs `python -m idlelib` without -n, which is the
   * subprocess mode IDLE defaults to. The demo source carries a
   * __IDLE_MODE__ placeholder for this page to fill in. */
  const mode = new URLSearchParams(location.search).get('mode') ?? 'auto';
  /* A pyshell that never reaches the probes still has to produce a
   * readable result, so the page finishes itself before the runner's
   * timeout and the partial state explains where it stopped. */
  globalScope.__idleFinish = finish;
  setTimeout(() => {
    if (!globalScope.__idleAcceptance) {
      note('watchdog fired before the demo finished');
      finish();
    }
  }, 60_000);
  const source = await (await fetch('/examples/idle-acceptance/demo.py')).text();
  const demoCode = source.replace('__IDLE_MODE__', mode);
  runDemo({
    pythonCode: demoCode,
    canvas: canvas!,
  });
  poll();
}

boot().catch((error) => {
  note(`driver error: ${String(error)}`);
  finish();
});
