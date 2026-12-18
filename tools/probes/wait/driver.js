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

    step('wake latency');
    /* The push has to end the suspension on its own turn. Before the wake
     * path the waiter slept out the rest of its interval, so a push that
     * landed just after a suspension started cost up to a whole interval
     * of latency. Five trials, worst case reported. */
    {
      const late = [];
      let ready = true;
      for (let trial = 0; trial < 5; trial++) {
        const started = performance.now();
        const pending = call(module, 'probe_wait', [400]);
        await sleep(25);
        const pushedAt = performance.now() - started;
        push();
        const status = await pending;
        const elapsed = performance.now() - started;
        if (status !== STATUS.READY) {
          ready = false;
          break;
        }
        late.push(elapsed - pushedAt);
      }
      const worst = late.length > 0 ? Math.max(...late) : 999;
      const wakes = Number(await call(module, 'probe_wake_count'));
      record(
        'push ends the wait on its own turn',
        ready && worst < 4,
        `worst=${worst.toFixed(1)}ms trials=${late.map((v) => v.toFixed(1)).join(',')} wakes=${wakes}`,
      );
    }

    step('idle wakeups');
    /* An endless wait with nothing to do. The suspension has no timer,
     * so the push is the only thing that ends it: one round, no poll. */
    {
      const started = performance.now();
      const pending = call(module, 'probe_wait', [-1]);
      await sleep(300);
      const pushedAt = performance.now() - started;
      push();
      const status = await pending;
      const elapsed = performance.now() - started;
      const rounds = Number(await call(module, 'probe_round_count'));
      record(
        'endless wait suspends without polling',
        status === STATUS.READY && rounds > 0 && rounds <= 2,
        `status=${label(status)} rounds=${rounds} elapsed=${elapsed.toFixed(1)}ms`,
      );
      record(
        'no timer wakes an idle wait',
        elapsed - pushedAt < 4,
        `afterPush=${(elapsed - pushedAt).toFixed(1)}ms`,
      );
    }

    step('wake coalescing');
    /* Two pushes in the same turn merge into one wakeup. The waiter takes
     * one event and the rest stay queued for the caller. */
    {
      const pending = call(module, 'probe_wait', [400]);
      await sleep(25);
      push();
      push();
      await pending;
      const merged = Number(await call(module, 'probe_wake_merged'));
      while (Number(await call(module, 'probe_pending_count')) > 0) {
        await call(module, 'probe_wait', [0]);
      }
      record(
        'a burst of pushes merges into one wakeup',
        merged >= 1,
        `merged=${merged}`,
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
    /* Deadline expires on its own. The interval table tightens as the
     * deadline approaches and its last step is 1 ms, so a bounded wait
     * returns near its deadline. The idle backoff belongs to an endless
     * wait only; if it leaked into this path the wait would come back up
     * to one backoff step late. Three trials, worst case reported. */
    {
      const elapsedList = [];
      let timedOut = true;
      for (let trial = 0; trial < 3; trial++) {
        const started = performance.now();
        const status = await call(module, 'probe_wait', [60]);
        elapsedList.push(performance.now() - started);
        if (status !== STATUS.TIMEOUT) {
          timedOut = false;
          break;
        }
      }
      const worst = elapsedList.length > 0 ? Math.max(...elapsedList) : 999;
      record(
        'deadline expires without an event',
        timedOut && worst >= 40,
        `worst=${worst.toFixed(1)}ms trials=${elapsedList.map((v) => v.toFixed(1)).join(',')}`,
      );
      record(
        'the idle backoff does not delay a bounded wait',
        timedOut && worst < 75,
        `worst=${worst.toFixed(1)}ms deadline=60ms`,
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

    /* The wake slot is part of the JSPI backend; a polling build has no
     * suspension to wake, so the counters must stay at zero. */
    record(
      'no wake slot without JSPI',
      (await call(module, 'probe_wake_count')) === 0 &&
        (await call(module, 'probe_wake_merged')) === 0,
      `wakes=${await call(module, 'probe_wake_count')}`,
    );

    step('helper loop');    /* The async helper: poll, yield, poll, until the event lands. */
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

  /* A queued evaluation retries by suspending in the wait core, and the
   * release of the eval frame wakes it. Without that wake the retry
   * waits out its interval, so the elapsed time after the release is the
   * measurement that separates the two. */
  if (expectSync) {
    step('eval release wake');
    {
      const entered = await call(module, 'probe_eval_enter');
      let returned = false;
      const pending = call(module, 'probe_wait_for_eval_release', [3000]).then(
        (status) => {
          returned = true;
          return status;
        },
      );
      await sleep(80);
      const whileHeld = returned;
      const started = performance.now();
      await call(module, 'probe_eval_leave');
      const status = await pending;
      const afterRelease = performance.now() - started;
      record(
        'a queued evaluation sleeps while the interpreter is held',
        entered === 1 && !whileHeld,
        `entered=${entered} returned=${whileHeld}`,
      );
      record(
        'the eval release wakes the queued evaluation',
        status === STATUS.READY && afterRelease < 4,
        `status=${label(status)} afterRelease=${afterRelease.toFixed(1)}ms`,
      );
    }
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

/**
 * tcl-poll checks. The Tcl-only runtime uses tcl-poll.c instead of the
 * library poll.c, and the file now delegates its blocking wait to the same
 * core. A pipe stands in for Tcl's notifier trigger, so a push is a real
 * fd becoming readable plus the wake every producer sends.
 */
export async function runTclPollSuite(module) {
  const results = [];
  const record = (name, ok, detail) => results.push({ name, ok, detail });

  const opened = await call(module, 'probe_poll_open');
  record('tcl-poll opens its trigger pipe', opened === 0, `open=${opened}`);

  const written = await call(module, 'probe_poll_push');
  const immediate = await call(module, 'probe_poll_now');
  record(
    'tcl-poll pipe reports readiness',
    written === 1 && immediate === 1,
    `written=${written} poll=${immediate} fds=${await call(module, 'probe_poll_fds')}`,
  );
  await call(module, 'probe_poll_drain');

  const pending = call(module, 'probe_poll_ready', [400]);
  await sleep(25);
  const started = performance.now();
  await call(module, 'probe_poll_push');
  const ready = await pending;
  const elapsed = performance.now() - started;
  record(
    'tcl-poll ends the poll on a producer wake',
    ready === 1 && elapsed < 4,
    `ready=${ready} afterPush=${elapsed.toFixed(1)}ms`,
  );
  const wakes = Number(await call(module, 'probe_wake_count'));
  record('tcl-poll counts the wake', wakes >= 1, `wakes=${wakes}`);
  await call(module, 'probe_poll_drain');

  const idle = call(module, 'probe_poll_ready', [-1]);
  await sleep(300);
  const idleStarted = performance.now();
  await call(module, 'probe_poll_push');
  const idleReady = await idle;
  const idleElapsed = performance.now() - idleStarted;
  const rounds = Number(await call(module, 'probe_poll_rounds'));
  record(
    'tcl-poll idle wait is event driven',
    idleReady === 1 && rounds > 0 && rounds <= 2,
    `ready=${idleReady} rounds=${rounds} afterPush=${idleElapsed.toFixed(1)}ms`,
  );
  await call(module, 'probe_poll_drain');

  /* A readiness probe is an observer, so the channel read that follows it
   * has to see every byte the writer sent. The lossy round replays the
   * fallback that dropped one byte, the two fixed rounds run the same shape
   * through poll() and through select(), the call Tcl's notifier makes. */
  const lossy = await call(module, 'probe_poll_lossy_round');
  record(
    'the pre-fix fallback drops the first byte',
    lossy === -5,
    `recovered=${lossy < 0 ? -lossy : lossy} of 6`,
  );

  const fixed = await call(module, 'probe_poll_fixed_round', [3]);
  record(
    'poll() leaves every byte for the reader',
    fixed === 6,
    `recovered=${fixed < 0 ? -fixed : fixed} of 6 after 3 probes`,
  );

  const selected = await call(module, 'probe_poll_select_round', [3]);
  record(
    'select() leaves every byte for the reader',
    selected === 6,
    `recovered=${selected < 0 ? -selected : selected} of 6 after 3 probes`,
  );

  const drained = await call(module, 'probe_poll_now');
  record(
    'no readiness is left once the reader catches up',
    drained === 0,
    `poll=${drained}`,
  );
  await call(module, 'probe_poll_drain');

  /* A closed peer has to end the channel at EOF on the first read after
   * the probe, not one data round later. */
  const eof = await call(module, 'probe_poll_eof_round');
  record(
    'a closed peer ends the read at EOF without another round',
    eof === 0,
    `step=${eof} revents=${await call(module, 'probe_poll_eof_revents')} firstRead=${await call(module, 'probe_poll_eof_read')}`,
  );

  /* The pushback slot is keyed by fd number, so a close has to drop a
   * pending byte before the number is handed to the next descriptor. */
  const closed = await call(module, 'probe_poll_close_round');
  record(
    'close drops the pushback byte before the fd is reused',
    closed === 0,
    `step=${closed} reused=${await call(module, 'probe_poll_close_reused')} revents=${await call(module, 'probe_poll_close_revents')} firstRead=${await call(module, 'probe_poll_close_read')}`,
  );

  /* dup2 replaces the destination without a close call, so it needs its
   * own hook to drop the byte that belonged to the replaced stream. */
  const replaced = await call(module, 'probe_poll_dup2_round');
  record(
    'dup2 drops the pushback byte of the descriptor it replaces',
    replaced === 0,
    `step=${replaced} reused=${await call(module, 'probe_poll_dup2_reused')} revents=${await call(module, 'probe_poll_dup2_revents')} firstRead=${await call(module, 'probe_poll_dup2_read')}`,
  );

  return results;
}

/**
 * Library poll checks. native/em_x11/poll.c is the copy every demo links,
 * and it carries the same one-byte pushback as the Tcl-only runtime. The
 * probe covers the observer contract, EOF after the peer closes, and the
 * two registries that are keyed by fd number across a close and reuse.
 */
export async function runLibraryPollSuite(module) {
  const results = [];
  const record = (name, ok, detail) => results.push({ name, ok, detail });

  const kept = await call(module, 'probe_lib_poll_keep_round', [3]);
  record(
    'library poll() leaves every byte for the reader',
    kept === 6,
    `recovered=${kept < 0 ? -kept : kept} of 6 after 3 probes`,
  );

  const eof = await call(module, 'probe_lib_poll_eof_round');
  record(
    'library poll() reports EOF after the peer closes',
    eof === 0,
    `step=${eof} revents=${await call(module, 'probe_lib_poll_eof_revents')} firstRead=${await call(module, 'probe_lib_poll_eof_read')}`,
  );

  const closed = await call(module, 'probe_lib_poll_close_round');
  record(
    'library close drops the pushback byte before the fd is reused',
    closed === 0,
    `step=${closed} reused=${await call(module, 'probe_lib_poll_close_reused')} revents=${await call(module, 'probe_lib_poll_close_revents')} firstRead=${await call(module, 'probe_lib_poll_close_read')}`,
  );

  const display = await call(module, 'probe_lib_poll_display_round');
  record(
    'library close drops the Display fd entry before the fd is reused',
    display === 0,
    `step=${display} reused=${await call(module, 'probe_lib_poll_display_reused')} revents=${await call(module, 'probe_lib_poll_display_revents')} firstRead=${await call(module, 'probe_lib_poll_display_read')}`,
  );

  const replaced = await call(module, 'probe_lib_poll_dup2_round');
  record(
    'library dup2 drops the state of the descriptor it replaces',
    replaced === 0,
    `step=${replaced} reused=${await call(module, 'probe_lib_poll_dup2_reused')} revents=${await call(module, 'probe_lib_poll_dup2_revents')} firstRead=${await call(module, 'probe_lib_poll_dup2_read')}`,
  );

  return results;
}

/**
 * Lossy library poll checks. A side module cannot link the read wrapper,
 * so the unit states EM_X11_POLL_ALLOW_BYTE_LOSS and drops the probed byte
 * on purpose. The counters must show the drop and the probe time, which is
 * what keeps the loss a measured property of the build instead of missing
 * input found later.
 */
export async function runLibraryPollLossySuite(module) {
  const results = [];
  const record = (name, ok, detail) => results.push({ name, ok, detail });

  const passes = 20;
  const beforeBytes = Number(await call(module, 'em_x11_poll_loss_bytes'));
  const rounds = await call(module, 'probe_lib_poll_lossy_round', [passes]);
  const afterBytes = Number(await call(module, 'em_x11_poll_loss_bytes'));
  const micros = Number(await call(module, 'em_x11_poll_loss_micros'));
  const maxMicros = Number(await call(module, 'em_x11_poll_loss_max_micros'));

  record(
    'a link without the read wrapper drops the probed byte',
    rounds === passes && afterBytes === beforeBytes + passes,
    `rounds=${rounds}/${passes} bytes ${beforeBytes}->${afterBytes}`,
  );
  record(
    'the dropped bytes are timed',
    Number.isFinite(micros) && micros > 0 && maxMicros > 0 && maxMicros <= micros,
    `total=${micros.toFixed(1)}us max=${maxMicros.toFixed(1)}us`,
  );
  await call(module, 'em_x11_poll_loss_reset');
  const resetBytes = Number(await call(module, 'em_x11_poll_loss_bytes'));
  const resetMicros = Number(await call(module, 'em_x11_poll_loss_micros'));
  const resetMaxMicros = Number(await call(module, 'em_x11_poll_loss_max_micros'));
  record(
    'the loss counters reset to zero',
    resetBytes === 0 && resetMicros === 0 && resetMaxMicros === 0,
    `bytes=${resetBytes} total=${resetMicros}us max=${resetMaxMicros}us`,
  );
  return results;
}

/**
 * Side-module checks. This build carries EM_X11_SIDE_MODULE and keeps
 * emscripten_sleep, so the wake path is the synchronous one that resolves
 * the host sleep's resolver. The suite proves it is not compiled empty.
 */
export async function runSideModuleSuite(module, options) {
  const push = options.push;
  const results = [];
  const record = (name, ok, detail) => results.push({ name, ok, detail });

  const sync = await call(module, 'probe_sync');
  record('side build keeps the sync backend', sync === 1, `probe_sync=${sync}`);

  const pending = call(module, 'probe_wait', [400]);
  await sleep(25);
  const pushedAt = performance.now();
  push();
  const status = await pending;
  const elapsed = performance.now() - pushedAt;
  record(
    'side-module wake ends the wait',
    status === STATUS.READY && elapsed < 4,
    `status=${label(status)} afterPush=${elapsed.toFixed(1)}ms`,
  );
  const wakes = Number(await call(module, 'probe_wake_count'));
  record('side module counts the wake', wakes >= 1, `wakes=${wakes}`);

  const idle = call(module, 'probe_wait', [-1]);
  await sleep(300);
  const idlePushedAt = performance.now();
  push();
  const idleStatus = await idle;
  const idleElapsed = performance.now() - idlePushedAt;
  const rounds = Number(await call(module, 'probe_round_count'));
  record(
    'side-module idle wait backs off',
    idleStatus === STATUS.READY && rounds > 0 && rounds <= 25 && idleElapsed < 4,
    `status=${label(idleStatus)} rounds=${rounds} afterPush=${idleElapsed.toFixed(1)}ms`,
  );

  /* The side-module shape links no read wrapper, so the readiness probe
   * has to drop the byte it consumes. The loss switch records every drop
   * with the probe time, and this is the same pipe path Tcl's notifier
   * takes. */
  const opened = await call(module, 'probe_poll_open');
  const beforeBytes = Number(await call(module, 'tcl_poll_loss_bytes'));
  let probed = opened === 0;
  for (let index = 0; index < 10 && probed; index++) {
    const written = await call(module, 'probe_poll_push');
    const ready = await call(module, 'probe_poll_now');
    probed = written === 1 && ready === 1;
  }
  await call(module, 'probe_poll_drain');
  const afterBytes = Number(await call(module, 'tcl_poll_loss_bytes'));
  const lossMicros = Number(await call(module, 'tcl_poll_loss_micros'));
  const lossMaxMicros = Number(await call(module, 'tcl_poll_loss_max_micros'));
  record(
    'side-module readiness probe counts the bytes it drops',
    probed && afterBytes === beforeBytes + 10,
    `bytes ${beforeBytes}->${afterBytes}`,
  );
  record(
    'side-module byte loss is timed',
    Number.isFinite(lossMicros) &&
      lossMicros > 0 &&
      lossMaxMicros > 0 &&
      lossMaxMicros <= lossMicros,
    `total=${lossMicros.toFixed(1)}us max=${lossMaxMicros.toFixed(1)}us`,
  );
  await call(module, 'tcl_poll_loss_reset');
  const resetBytes = Number(await call(module, 'tcl_poll_loss_bytes'));
  const resetMicros = Number(await call(module, 'tcl_poll_loss_micros'));
  const resetMaxMicros = Number(await call(module, 'tcl_poll_loss_max_micros'));
  record(
    'the side-module loss counters reset to zero',
    resetBytes === 0 && resetMicros === 0 && resetMaxMicros === 0,
    `bytes=${resetBytes} total=${resetMicros}us max=${resetMaxMicros}us`,
  );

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
