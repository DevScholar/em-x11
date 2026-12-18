/*
 * Assertion driver for the wait-core probe.
 *
 * The same file runs on the page and inside a Worker so the loop can be
 * checked with and without DOM access, which is where the Tk dialog
 * path has to work.
 */

import {
  FRAME_INTERVAL_MS,
  cancelFrame,
  requestFrame,
} from './scheduler.js';

export const STATUS = { READY: 0, TIMEOUT: 1, SUSPEND: 2, REFUSED: 3 };

const KIND_LABEL = { 0: 'READY', 1: 'TIMEOUT', 2: 'SUSPEND', 3: 'REFUSED' };

function label(status) {
  return KIND_LABEL[status] ?? String(status);
}

function sleep(ms) {
  return new Promise((resolve) => setTimeout(resolve, ms));
}

async function call(module, name, args = []) {
  const ret = module.ccall(name, 'number', args.map(() => 'number'), args);
  /* JSPI-wrapped exports return a Promise; plain exports return a
   * number. Awaiting a number is harmless. */
  return await ret;
}

/** Raw ccall result, so a caller can tell a Promise from a number. */
function rawCall(module, name, args = []) {
  return module.ccall(name, 'number', args.map(() => 'number'), args);
}

/**
 * @param module Emscripten module instance (ccall available)
 * @param options { push: () => void, expectSync: boolean, log?: fn }
 */
export async function runSuite(module, options) {
  const push = options.push;
  const pushDialog = options.pushDialog ?? push;
  const closeDialog = options.closeDialog ?? pushDialog;
  const expectSync = options.expectSync;
  const step = options.onStep ?? (() => {});
  const results = [];
  const record = (name, ok, detail) => {
    results.push({ name, ok, detail });
  };

  step('backend query');
  const sync = await call(module, 'probe_sync');
  record(
    'backend matches build',
    (sync === 1) === expectSync,
    `probe_sync=${sync} expected=${expectSync ? 1 : 0}`,
  );

  record(
    'no frame leaked at rest',
    (await call(module, 'probe_depth')) === 0 &&
      (await call(module, 'probe_blocking')) === 0,
    `depth=${await call(module, 'probe_depth')}`,
  );

  step('idle zero timeout');
  /* Idle, zero timeout: probe once and report timeout without waiting. */
  {
    const started = performance.now();
    const status = await call(module, 'probe_wait', [0]);
    const elapsed = performance.now() - started;
    record(
      'zero timeout does not block',
      status === STATUS.TIMEOUT && elapsed < 100,
      `status=${label(status)} elapsed=${elapsed.toFixed(1)}ms`,
    );
  }

  step('queued zero timeout');
  /* Event already queued, zero timeout. */
  {
    const before = await call(module, 'probe_consumed');
    push();
    const status = await call(module, 'probe_wait', [0]);
    const after = await call(module, 'probe_consumed');
    record(
      'queued event is taken without waiting',
      status === STATUS.READY && after === before + 1,
      `status=${label(status)} consumed ${before}->${after}`,
    );
  }

  if (expectSync) {
    step('push during wait');
    /* A button press arrives while the caller is blocked inside the
     * wait. This is the tk_messageBox case. */
    {
      const before = await call(module, 'probe_consumed');
      const started = performance.now();
      const pending = call(module, 'probe_wait', [400]);
      await sleep(25);
      const duringDepth = await call(module, 'probe_depth');
      const duringBlocking = await call(module, 'probe_blocking');
      const outerRefused = await call(module, 'probe_enter_outer');
      push();
      const status = await pending;
      const elapsed = performance.now() - started;
      const after = await call(module, 'probe_consumed');
      record(
        'wait suspends then takes the pushed event',
        status === STATUS.READY && after === before + 1 && elapsed >= 15,
        `status=${label(status)} elapsed=${elapsed.toFixed(1)}ms consumed ${before}->${after}`,
      );
      record(
        'blocking frame owns the loop',
        duringDepth === 1 && duringBlocking === 1,
        `depth=${duringDepth} blocking=${duringBlocking}`,
      );
      record(
        'outer pump refused during a wait',
        outerRefused === 0,
        `enter_outer=${outerRefused}`,
      );
    }

    step('nested dialog');
    /* Nested dialog: depth 2, outer pump still refused, event taken by
     * the inner loop only. */
    {
      const before = await call(module, 'probe_consumed');
      const pending = call(module, 'probe_dialog', [400]);
      await sleep(25);
      const duringDepth = await call(module, 'probe_depth');
      const outerRefused = await call(module, 'probe_enter_outer');
      pushDialog();
      const status = await pending;
      const after = await call(module, 'probe_consumed');
      const endDepth = await call(module, 'probe_depth');
      record(
        'nested dialog stacks frames and consumes its event',
        status === STATUS.READY && duringDepth === 2 && after === before + 1,
        `status=${label(status)} depth=${duringDepth} consumed ${before}->${after}`,
      );
      record(
        'outer pump refused while the dialog owns the loop',
        outerRefused === 0,
        `enter_outer=${outerRefused}`,
      );
      record(
        'frames unwind after the dialog closes',
        endDepth === 0 && (await call(module, 'probe_blocking')) === 0,
        `depth=${endDepth}`,
      );
    }

    step('deadline');
    /* Deadline expires on its own. */
    {
      const started = performance.now();
      const status = await call(module, 'probe_wait', [60]);
      const elapsed = performance.now() - started;
      record(
        'deadline expires without an event',
        status === STATUS.TIMEOUT && elapsed >= 40,
        `status=${label(status)} elapsed=${elapsed.toFixed(1)}ms`,
      );
    }
  } else {
    step('suspend without hang');
    /* No JSPI: the wait must return at once and leave no frame. */
    {
      const started = performance.now();
      const status = await call(module, 'probe_wait', [400]);
      const elapsed = performance.now() - started;
      const depth = await call(module, 'probe_depth');
      record(
        'blocking wait reports SUSPEND without hanging',
        status === STATUS.SUSPEND && elapsed < 100 && depth === 0,
        `status=${label(status)} elapsed=${elapsed.toFixed(1)}ms depth=${depth}`,
      );
    }

    step('helper loop');
    /* The async helper: poll, yield, poll, until the event lands. */
    {
      const before = await call(module, 'probe_consumed');
      const started = performance.now();
      let ready = false;
      let polls = 0;
      const timer = setTimeout(push, 40);
      while (performance.now() - started < 1000) {
        const status = await call(module, 'probe_wait', [0]);
        polls++;
        if (status === STATUS.READY) {
          ready = true;
          break;
        }
        await sleep(1);
      }
      clearTimeout(timer);
      const after = await call(module, 'probe_consumed');
      record(
        'helper loop picks up the pushed event',
        ready && after === before + 1 && polls > 1,
        `polls=${polls} consumed ${before}->${after}`,
      );
    }

    /* Outer frames still work in the polling mode. */
    {
      const entered = await call(module, 'probe_enter_outer');
      const depth = await call(module, 'probe_depth');
      await call(module, 'probe_leave');
      const endDepth = await call(module, 'probe_depth');
      record(
        'outer frame enters and leaves',
        entered === 1 && depth === 1 && endDepth === 0,
        `entered=${entered} depth=${depth} end=${endDepth}`,
      );
    }
  }

  /* Dialog close. The host awaits a wasm entry that returns when the
   * dialog window is destroyed, which is the moment tk_messageBox
   * finishes. */
  {
    step('dialog close');
    const windowId = Number(await call(module, 'probe_dialog_open'));
    const raw = rawCall(module, 'em_x11_wait_for_window_gone', [windowId, 600]);
    const awaitable = typeof raw?.then === 'function';

    if (expectSync) {
      record(
        'dialog entry is awaitable under JSPI',
        awaitable,
        `returnsPromise=${awaitable}`,
      );
      const started = performance.now();
      await sleep(25);
      const depthDuring = await call(module, 'probe_depth');
      closeDialog();
      const gone = Number(await raw);
      const elapsed = performance.now() - started;
      record(
        'dialog wait resolves when the window closes',
        gone === 1 && elapsed >= 15,
        `gone=${gone} elapsed=${elapsed.toFixed(1)}ms`,
      );
      record(
        'dialog wait holds a loop frame',
        depthDuring === 1,
        `depth=${depthDuring}`,
      );
    } else {
      const gone = Number(await raw);
      record(
        'dialog wait does not block without JSPI',
        gone === 0 && !awaitable,
        `gone=${gone} returnsPromise=${awaitable}`,
      );
      const started = performance.now();
      const timer = setTimeout(closeDialog, 40);
      let closed = 0;
      while (performance.now() - started < 1000) {
        const status = Number(
          await call(module, 'em_x11_wait_for_window_gone', [windowId, 0]),
        );
        if (status === 1) {
          closed = 1;
          break;
        }
        await sleep(1);
      }
      clearTimeout(timer);
      record('helper poll sees the dialog close', closed === 1, `closed=${closed}`);
    }

    const after = Number(
      await call(module, 'em_x11_wait_for_window_gone', [windowId, 600]),
    );
    record('closed dialog reports at once', after === 1, `result=${after}`);
  }

  /* Event budget. A nested loop that services events must not let a
   * 0 ms timer flood keep it from reaching the probe. */
  {
    step('event budget');
    const budget = 4;

    const startFlood = () => {
      let running = true;
      const tick = () => {
        if (!running) return;
        module.ccall('probe_push_event', null, [], []);
        setTimeout(tick, 0);
      };
      setTimeout(tick, 0);
      return () => {
        running = false;
      };
    };

    if (expectSync) {
      const windowId = Number(await call(module, 'probe_dialog_open'));
      await call(module, 'probe_reset_dispatched');
      const stopFlood = startFlood();
      const started = performance.now();
      setTimeout(closeDialog, 40);
      const status = await call(module, 'probe_wait_window_budgeted', [
        windowId,
        1500,
        budget,
      ]);
      const elapsed = performance.now() - started;
      stopFlood();
      const rounds = Number(await call(module, 'probe_round_count'));
      const maxRound = Number(await call(module, 'probe_max_round_events'));
      const dispatched = Number(await call(module, 'probe_dispatched'));

      record(
        'dialog closes under a 0 ms timer flood',
        status === STATUS.READY && elapsed < 800,
        `status=${label(status)} elapsed=${elapsed.toFixed(1)}ms`,
      );
      record(
        'per-round events stay within budget',
        maxRound > 0 && maxRound <= budget,
        `max=${maxRound} budget=${budget}`,
      );
      record('rounds stay bounded', rounds > 0 && rounds <= 400, `rounds=${rounds}`);
      record('flood events are serviced', dispatched > 0, `dispatched=${dispatched}`);

      /* Same flood, no close, short deadline. The wait has to end and
       * must not run rounds without suspending. */
      const idleWindow = Number(await call(module, 'probe_dialog_open'));
      const stopFloodAgain = startFlood();
      const startedTimeout = performance.now();
      const timeoutStatus = await call(module, 'probe_wait_window_budgeted', [
        idleWindow,
        120,
        budget,
      ]);
      const timeoutElapsed = performance.now() - startedTimeout;
      stopFloodAgain();
      const timeoutRounds = Number(await call(module, 'probe_round_count'));
      record(
        'deadline expires under a flood',
        timeoutStatus === STATUS.TIMEOUT && timeoutElapsed < 800,
        `status=${label(timeoutStatus)} elapsed=${timeoutElapsed.toFixed(1)}ms`,
      );
      record(
        'no unbounded spin under a flood',
        timeoutRounds > 0 && timeoutRounds <= 400,
        `rounds=${timeoutRounds}`,
      );
      closeDialog();
    } else {
      const windowId = Number(await call(module, 'probe_dialog_open'));
      const started = performance.now();
      const status = await call(module, 'probe_wait_window_budgeted', [
        windowId,
        400,
        budget,
      ]);
      const elapsed = performance.now() - started;
      const rounds = Number(await call(module, 'probe_round_count'));
      record(
        'budgeted wait returns at once without JSPI',
        status === STATUS.SUSPEND && elapsed < 100 && rounds === 0,
        `status=${label(status)} elapsed=${elapsed.toFixed(1)}ms rounds=${rounds}`,
      );
      closeDialog();
    }
  }

  /* Evaluation owner lock. A Tk application entry keeps Tcl_Eval on the
   * wasm stack for the whole evaluation, including a tk_messageBox it
   * suspends inside, so a second evaluation has to be refused instead of
   * running on top of the interpreter. The dialog the evaluation waits
   * on still gets its events: the lock gates a second evaluation and the
   * outer pump, not the nested loop of the frame that already owns it. */
  {
    step('eval owner lock');
    const entered = await call(module, 'probe_eval_enter');
    const depth = await call(module, 'probe_depth');
    const evaluating = await call(module, 'probe_evaluating');
    const secondEval = await call(module, 'probe_eval_enter');
    const depthAfterSecond = await call(module, 'probe_depth');
    const outer = await call(module, 'probe_enter_outer');

    record(
      'eval frame owns the loop',
      entered === 1 && depth === 1 && evaluating === 1,
      `entered=${entered} depth=${depth} evaluating=${evaluating}`,
    );
    record(
      'second eval is refused while one runs',
      secondEval === 0 && depthAfterSecond === 1,
      `enter_eval=${secondEval} depth=${depthAfterSecond}`,
    );
    record(
      'outer pump refused while an eval owns the loop',
      outer === 0,
      `enter_outer=${outer}`,
    );

    const windowId = Number(await call(module, 'probe_dialog_open'));
    if (expectSync) {
      const pending = call(module, 'probe_wait_window_budgeted', [
        windowId,
        600,
        4,
      ]);
      await sleep(25);
      const duringDepth = await call(module, 'probe_depth');
      const duringEval = await call(module, 'probe_evaluating');
      const duringSecond = await call(module, 'probe_eval_enter');
      closeDialog();
      const status = await pending;
      const afterDepth = await call(module, 'probe_depth');
      record(
        'dialog inside an eval stacks on the eval frame',
        status === STATUS.READY &&
          duringDepth === 2 &&
          duringEval === 1 &&
          afterDepth === 1,
        `status=${label(status)} depth=${duringDepth} evaluating=${duringEval} after=${afterDepth}`,
      );
      record(
        'eval request refused while the dialog is suspended',
        duringSecond === 0,
        `enter_eval=${duringSecond}`,
      );
    } else {
      const status = await call(module, 'probe_wait_window_budgeted', [
        windowId,
        400,
        4,
      ]);
      const duringDepth = await call(module, 'probe_depth');
      closeDialog();
      record(
        'blocking call inside an eval reports SUSPEND',
        status === STATUS.SUSPEND && duringDepth === 1,
        `status=${label(status)} depth=${duringDepth}`,
      );
    }

    await call(module, 'probe_eval_leave');
    const endDepth = await call(module, 'probe_depth');
    const endEval = await call(module, 'probe_evaluating');
    const outerAfter = await call(module, 'probe_enter_outer');
    if (outerAfter === 1) await call(module, 'probe_leave');
    record(
      'eval lock releases for the outer pump',
      endDepth === 0 && endEval === 0 && outerAfter === 1,
      `depth=${endDepth} evaluating=${endEval} enter_outer=${outerAfter}`,
    );
  }

  return results;
}

/** Frame scheduler checks. Chrome 157 has rAF in workers, so the absence
 *  case is produced by removing the global for the duration of the test
 *  instead of assuming anything about the context. */
export async function runSchedulerSuite() {
  const results = [];
  const record = (name, ok, detail) => results.push({ name, ok, detail });
  const nativeRaf = typeof requestAnimationFrame === 'function';

  record(
    'frame source present',
    nativeRaf || typeof setTimeout === 'function',
    `native rAF=${nativeRaf}`,
  );

  for (const label of ['native', 'without rAF']) {
    const savedRequest = globalThis.requestAnimationFrame;
    const savedCancel = globalThis.cancelAnimationFrame;
    if (label === 'without rAF') {
      Object.defineProperty(globalThis, 'requestAnimationFrame', {
        value: undefined,
        configurable: true,
        writable: true,
      });
      Object.defineProperty(globalThis, 'cancelAnimationFrame', {
        value: undefined,
        configurable: true,
        writable: true,
      });
    }
    try {
      let fired = 0;
      await new Promise((resolve) => {
        requestFrame(() => {
          fired++;
          resolve();
        });
      });
      record(`${label}: scheduled frame runs once`, fired === 1, `fired=${fired}`);

      let cancelled = 0;
      const handle = requestFrame(() => {
        cancelled++;
      });
      cancelFrame(handle);
      await sleep(FRAME_INTERVAL_MS * 6);
      record(`${label}: cancelled frame never runs`, cancelled === 0, `cancelled=${cancelled}`);
    } finally {
      Object.defineProperty(globalThis, 'requestAnimationFrame', {
        value: savedRequest,
        configurable: true,
        writable: true,
      });
      Object.defineProperty(globalThis, 'cancelAnimationFrame', {
        value: savedCancel,
        configurable: true,
        writable: true,
      });
    }
  }

  return results;
}

export function summarize(results) {
  const failed = results.filter((entry) => !entry.ok);
  const lines = results.map(
    (entry) =>
      `${entry.ok ? 'ok  ' : 'FAIL'} ${entry.name} (${entry.detail})`,
  );
  return {
    ok: failed.length === 0,
    passed: results.length - failed.length,
    total: results.length,
    lines,
  };
}
