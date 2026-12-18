/*
 * Headless driver for the pyodide-tk dialog acceptance.
 *
 * Boots examples/dialog-acceptance/demo.py through the ordinary
 * demo-harness path, then clicks the Tk buttons with DOM mouse events
 * on the canvas. Everything asserted here is the state the Python
 * program publishes from the widgets it shows, so a dialog that stops
 * the event loop fails the heartbeat check instead of hanging silently.
 *
 * The runner in run-dialog-acceptance.mjs reads window.__dialogAcceptance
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
  heartbeat: number;
  status: string;
  buttons: Record<string, Box>;
  dialog: {
    path: string;
    buttons: Record<string, Box>;
    items?: Record<string, Box>;
  } | null;
}

interface PollLossState {
  bytes: number;
  micros: number;
  maxMicros: number;
  samples: number;
  resets: number;
  at: number;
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
const canvas = document.getElementById('canvas') as HTMLCanvasElement | null;
const globalScope = globalThis as unknown as Record<string, unknown>;

if (!canvas) throw new Error('driver: missing #canvas');

let frameCount = 0;
function countFrame(): void {
  frameCount++;
  requestAnimationFrame(countFrame);
}
requestAnimationFrame(countFrame);

function note(line: string): void {
  lines.push(line);
  if (log) log.textContent += `\n${line}`;
  // eslint-disable-next-line no-console
  console.log('[dialog-acceptance]', line);
}

function record(name: string, ok: boolean, detail: string): void {
  results.push({ name, ok, detail });
  note(`${ok ? 'PASS' : 'FAIL'} ${name}: ${detail}`);
}

function publishResult(done: boolean): void {
  const failed = results.filter((item) => !item.ok).length;
  const payload: Results = {
    done,
    ok: done && failed === 0 && results.length > 0,
    lines,
    results,
    summary: `${results.length - failed}/${results.length} checks passed`,
  };
  globalScope.__dialogAcceptance = payload;
}

const sleep = (ms: number): Promise<void> =>
  new Promise((resolve) => setTimeout(resolve, ms));

function readState(): DialogState | null {
  const raw = globalScope.__pyodideTkDemoState;
  if (typeof raw !== 'string') return null;
  try {
    return JSON.parse(raw) as DialogState;
  } catch {
    return null;
  }
}

function readPollLoss(): PollLossState | null {
  const raw = globalScope.__pyodideTkPollLoss;
  if (!raw || typeof raw !== 'object') return null;
  return raw as PollLossState;
}

function pollLossPanelVisible(): boolean {
  const panel = document.getElementById('poll-loss');
  return Boolean(panel && panel.getBoundingClientRect().height > 0);
}

async function waitFor<T>(
  label: string,
  check: () => T | null | undefined,
  timeoutMs: number,
): Promise<T> {
  const deadline = performance.now() + timeoutMs;
  while (performance.now() < deadline) {
    const value = check();
    if (value) return value;
    await sleep(50);
  }
  throw new Error(`${label} did not appear within ${timeoutMs}ms`);
}

/* Click through the same listeners a user drives: mousemove first so
 * em-x11 has a pointer trace, mousedown on the canvas, mouseup on the
 * window like a real release. */
function clickCanvasPoint(point: { x: number; y: number }): void {
  const rect = canvas!.getBoundingClientRect();
  const clientX = rect.left + (point.x / canvas!.width) * rect.width;
  const clientY = rect.top + (point.y / canvas!.height) * rect.height;
  const base = { bubbles: true, cancelable: true, clientX, clientY };
  window.dispatchEvent(new MouseEvent('mousemove', base));
  canvas!.dispatchEvent(
    new MouseEvent('mousedown', { ...base, button: 0, buttons: 1 }),
  );
  window.dispatchEvent(
    new MouseEvent('mouseup', { ...base, button: 0, buttons: 0 }),
  );
}

function centerOf(box: Box): { x: number; y: number } {
  return { x: box.x + Math.floor(box.width / 2), y: box.y + Math.floor(box.height / 2) };
}

interface PickerCase {
  name: string;
  button: string;
  confirm: string;
  statusPrefix: string;
  expected: string;
  item?: string;
  clickButton?: string;
}

async function runPickerCase(spec: PickerCase): Promise<void> {
  const before = readState();
  if (!before) {
    record(`${spec.name} main window state is readable`, false, 'state=null');
    return;
  }
  clickCanvasPoint(centerOf(before.buttons[spec.button]));
  const opened = await waitFor(
    `${spec.name} dialog`,
    () => {
      const state = readState();
      return state?.dialog ? state : null;
    },
    20000,
  );
  let dialog = opened.dialog!;
  if (spec.item) {
    const ready = await waitFor(
      `${spec.name} item row`,
      () => {
        const state = readState();
        return state?.dialog?.items?.[spec.item!] ? state : null;
      },
      5000,
    );
    dialog = ready.dialog!;
  }
  record(
    `${spec.name} opens a Toplevel dialog with its own controls`,
    Boolean(dialog.buttons[spec.confirm]?.width) && Boolean(dialog.buttons.cancel?.width),
    `buttons=${Object.keys(dialog.buttons).join(',')}`,
  );
  if (spec.item) {
    record(
      `${spec.name} lists ${spec.item}`,
      Boolean(dialog.items?.[spec.item]?.width),
      `items=${Object.keys(dialog.items ?? {}).join(',')}`,
    );
  }
  globalScope.__dialogStage = `${spec.name}-open`;

  const heartbeatBefore = opened.heartbeat;
  const framesBefore = frameCount;
  await sleep(800);
  const during = readState()!;
  record(
    `${spec.name} heartbeat keeps counting while the dialog is open`,
    during.heartbeat - heartbeatBefore >= 4,
    `${heartbeatBefore} -> ${during.heartbeat}`,
  );
  record(
    `${spec.name} page stays responsive while the dialog is open`,
    frameCount - framesBefore >= 10,
    `animation frames ${framesBefore} -> ${frameCount}`,
  );

  if (spec.item) {
    const itemBox = readState()!.dialog?.items?.[spec.item];
    if (itemBox) {
      clickCanvasPoint(centerOf(itemBox));
      await sleep(150);
    }
  }
  if (spec.clickButton) {
    const control = readState()!.dialog?.buttons[spec.clickButton];
    record(
      `${spec.name} exposes the ${spec.clickButton} control`,
      Boolean(control?.width),
      `buttons=${Object.keys(readState()!.dialog?.buttons ?? {}).join(',')}`,
    );
    if (control) {
      clickCanvasPoint(centerOf(control));
      await sleep(150);
    }
  }
  const confirmBox = readState()!.dialog?.buttons[spec.confirm];
  if (!confirmBox) {
    record(`${spec.name} confirm control is clickable`, false, 'confirm=null');
    return;
  }
  clickCanvasPoint(centerOf(confirmBox));
  const returned = await waitFor(
    `${spec.name} return`,
    () => {
      const state = readState();
      return state && state.status.startsWith(spec.statusPrefix) ? state : null;
    },
    20000,
  );
  record(
    `${spec.name} returns the value read from its widgets and the main window shows it`,
    returned.status === spec.expected && returned.dialog === null,
    `status=${JSON.stringify(returned.status)}`,
  );
  globalScope.__dialogStage = `${spec.name}-done`;
}

async function run(): Promise<void> {
  const pythonCode = await fetch('/examples/dialog-acceptance/demo.py').then((response) => {
    if (!response.ok) throw new Error(`fetch demo.py: ${response.status}`);
    return response.text();
  });

  runDemo({ pythonCode, canvas: canvas! });

  const initial = await waitFor(
    'mapped main window',
    () => {
      const state = readState();
      return state && state.buttons.showinfo && state.buttons.showinfo.width > 40 ? state : null;
    },
    240000,
  );
  record(
    'Python Tk window boots and publishes state',
    initial.heartbeat >= 1,
    `heartbeat=${initial.heartbeat} status=${JSON.stringify(initial.status)}`,
  );
  record(
    'main window exposes both message box buttons',
    Boolean(initial.buttons.showinfo?.width) && Boolean(initial.buttons.askokcancel?.width),
    `showinfo=${JSON.stringify(initial.buttons.showinfo)} askokcancel=${JSON.stringify(initial.buttons.askokcancel)}`,
  );
  record(
    'main window exposes the file and colour picker buttons',
    Boolean(initial.buttons.openfile?.width) &&
      Boolean(initial.buttons.savefile?.width) &&
      Boolean(initial.buttons.askdirectory?.width) &&
      Boolean(initial.buttons.askcolor?.width),
    `openfile=${Boolean(initial.buttons.openfile?.width)} savefile=${Boolean(initial.buttons.savefile?.width)} askdirectory=${Boolean(initial.buttons.askdirectory?.width)} askcolor=${Boolean(initial.buttons.askcolor?.width)}`,
  );

  /* ---- idle heartbeat ------------------------------------------------ */
  {
    const before = initial.heartbeat;
    await sleep(600);
    const after = readState()?.heartbeat ?? before;
    record(
      'heartbeat advances while idle',
      after - before >= 3,
      `${before} -> ${after}`,
    );
  }

  /* ---- showinfo ------------------------------------------------------ */
  {
    const before = readState()!;
    clickCanvasPoint(centerOf(before.buttons.showinfo));
    const opened = await waitFor(
      'showinfo dialog',
      () => {
        const state = readState();
        return state?.dialog ? state : null;
      },
      20000,
    );
    const okButton = opened.dialog!.buttons.ok;
    record(
      'showinfo opens a real Tk message box',
      Boolean(okButton?.width),
      `dialog=${opened.dialog!.path} buttons=${Object.keys(opened.dialog!.buttons).join(',')} ok=${JSON.stringify(okButton)}`,
    );
    globalScope.__dialogStage = 'dialog-open';

    const heartbeatBefore = opened.heartbeat;
    const framesBefore = frameCount;
    const statusBefore = opened.status;
    const lossBefore = readPollLoss();
    await sleep(1000);
    const during = readState()!;
    const lossDuring = readPollLoss();
    record(
      'heartbeat keeps counting while the dialog is open',
      during.heartbeat - heartbeatBefore >= 5,
      `${heartbeatBefore} -> ${during.heartbeat}`,
    );
    record(
      'the page stays responsive while the dialog is open',
      frameCount - framesBefore >= 10,
      `animation frames ${framesBefore} -> ${frameCount}`,
    );
    record(
      'the main window still reports the call as pending',
      statusBefore === 'showinfo pending' && during.status === 'showinfo pending',
      `status=${JSON.stringify(during.status)}`,
    );
    record(
      'byte loss statistics stay visible while the dialog is open',
      pollLossPanelVisible() &&
        lossDuring !== null &&
        lossDuring.bytes >= 4 &&
        lossDuring.micros > 0 &&
        document.getElementById('poll-loss-bytes')?.textContent ===
          String(lossDuring.bytes),
      `panel=${pollLossPanelVisible()} samples=${lossBefore?.samples} -> ${lossDuring?.samples} bytes=${lossDuring?.bytes} shown=${document.getElementById('poll-loss-bytes')?.textContent} total=${lossDuring?.micros?.toFixed(1)}us`,
    );

    clickCanvasPoint(centerOf(okButton));
    const returned = await waitFor(
      'showinfo return',
      () => {
        const state = readState();
        return state && state.status.startsWith('showinfo returned:') ? state : null;
      },
      20000,
    );
    record(
      'showinfo returns ok and the main window shows it',
      returned.status === 'showinfo returned: ok' && returned.dialog === null,
      `status=${JSON.stringify(returned.status)}`,
    );

    /* Reset control: the page sends the request, the worker clears the
     * library counters and replies with the cleared values. */
    const resetsBefore = readPollLoss()?.resets ?? 0;
    (document.getElementById('poll-loss-reset') as HTMLButtonElement | null)?.click();
    const cleared = await waitFor(
      'poll loss reset',
      () => {
        const state = readPollLoss();
        return state && state.resets > resetsBefore ? state : null;
      },
      5000,
    );
    record(
      'the reset control clears the byte loss counters',
      cleared.bytes === 0 &&
        cleared.micros === 0 &&
        cleared.maxMicros === 0 &&
        document.getElementById('poll-loss-bytes')?.textContent === '0',
      `bytes=${cleared.bytes} total=${cleared.micros}us max=${cleared.maxMicros}us resets=${cleared.resets}`,
    );
    globalScope.__dialogStage = 'showinfo-done';
  }

  /* ---- askokcancel --------------------------------------------------- */
  {
    const before = readState()!;
    clickCanvasPoint(centerOf(before.buttons.askokcancel));
    const opened = await waitFor(
      'askokcancel dialog',
      () => {
        const state = readState();
        return state?.dialog ? state : null;
      },
      20000,
    );
    const cancelButton = opened.dialog!.buttons.cancel;
    record(
      'askokcancel opens a dialog with an ok and a cancel button',
      Boolean(opened.dialog!.buttons.ok?.width) && Boolean(cancelButton?.width),
      `buttons=${Object.keys(opened.dialog!.buttons).join(',')}`,
    );
    globalScope.__dialogStage = 'ask-dialog-open';

    const heartbeatBefore = opened.heartbeat;
    await sleep(600);
    const during = readState()!;
    record(
      'heartbeat keeps counting while askokcancel is open',
      during.heartbeat - heartbeatBefore >= 3,
      `${heartbeatBefore} -> ${during.heartbeat}`,
    );

    clickCanvasPoint(centerOf(cancelButton!));
    const returned = await waitFor(
      'askokcancel return',
      () => {
        const state = readState();
        return state && state.status.startsWith('askokcancel returned:') ? state : null;
      },
      20000,
    );
    record(
      'askokcancel returns False after Cancel and the main window shows it',
      returned.status === 'askokcancel returned: False' && returned.dialog === null,
      `status=${JSON.stringify(returned.status)}`,
    );
  }

  /* ---- askopenfilename ----------------------------------------------- */
  await runPickerCase({
    name: 'askopenfilename',
    button: 'openfile',
    confirm: 'open',
    statusPrefix: 'open returned:',
    expected: 'open returned: /tmp/em-x11-picker/open-me.txt',
    item: 'open-me.txt',
  });

  /* ---- asksaveasfilename --------------------------------------------- */
  await runPickerCase({
    name: 'asksaveasfilename',
    button: 'savefile',
    confirm: 'save',
    statusPrefix: 'save returned:',
    expected: 'save returned: /tmp/em-x11-picker/saved.txt',
  });

  /* ---- askdirectory --------------------------------------------------- */
  await runPickerCase({
    name: 'askdirectory',
    button: 'askdirectory',
    confirm: 'select',
    statusPrefix: 'directory returned:',
    expected: 'directory returned: /tmp/em-x11-picker/subdir',
    item: 'subdir',
  });

  /* ---- askcolor ------------------------------------------------------- */
  await runPickerCase({
    name: 'askcolor',
    button: 'askcolor',
    confirm: 'ok',
    statusPrefix: 'color returned:',
    expected: "color returned: ((74, 217, 196), '#4ad9c4')",
    clickButton: 'teal',
  });

  /* ---- worker health -------------------------------------------------- */
  {
    const text = log?.textContent ?? '';
    const failure = [
      'SuspendError',
      'worker ERROR',
      'worker script error',
      'RuntimeError: memory access out of bounds',
      'unreachable',
    ].find((needle) => text.includes(needle));
    record('no worker error during the run', failure === undefined, failure ?? 'clean');
  }

  globalScope.__dialogStage = 'done';
  publishResult(true);
  note('driver finished');
}

run().catch((error) => {
  const detail = String(error && (error as Error).stack ? (error as Error).stack : error);
  record('driver completed without an exception', false, detail);
  publishResult(true);
});
