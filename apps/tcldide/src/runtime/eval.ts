/**
 * eval — runTcl and runTclAsync wrappers around tcldide_eval.
 *
 * Two paths:
 *   makeEval   — Tk build:  c_eval is JSPI-wrapped (returns Promise).
 *                runTclAsync awaits it; runTcl uses a sync-XHR trampoline.
 *   makeEvalBase — Base build: c_eval is a plain sync export (returns
 *                number). runTcl calls it directly. c_eval_async is the
 *                JSPI-wrapped variant for runTclAsync.
 */

import { TclError } from '../errors.js';

export interface EvalAPI {
  runTcl(code: string): string;
  runTclAsync(code: string): Promise<string>;
  /** Tk build only. Runs the script now, or holds it until the evaluation
   *  that owns the interpreter returns, then resolves with its result. */
  runTclQueued?(code: string, options?: QueuedEvalOptions): Promise<string>;
}

export interface QueuedEvalOptions {
  /** How long to wait for the owning evaluation to return. */
  timeoutMs?: number;
  /** Delay between retries while the loop is still owned. */
  pollMs?: number;
}

/* ---- base build (sync c_eval + async c_eval_async) ---- */

export interface BaseEvalBindings {
  c_eval(code: string): number;
  c_eval_async(code: string): Promise<number>;
  c_result(): string;
}

export function makeEvalBase(bindings: BaseEvalBindings): EvalAPI {
  const runTclAsync = async (code: string): Promise<string> => {
    const rc = await bindings.c_eval_async(code);
    const result = bindings.c_result();
    if (rc !== 0) throw new TclError(result);
    return result;
  };

  const runTcl = (code: string): string => {
    const rc = bindings.c_eval(code);
    const result = bindings.c_result();
    if (rc !== 0) throw new TclError(result);
    return result;
  };

  return { runTcl, runTclAsync };
}

/* ---- Tk build (JSPI c_eval → sync-XHR trampoline for runTcl) ---- */

const _syncXhrSupported = (() => {
  try {
    const xhr = new XMLHttpRequest();
    xhr.open('GET', 'data:text/plain,', false);
    xhr.send();
    return true;
  } catch {
    return false;
  }
})();

export interface TkEvalBindings {
  c_eval(code: string): Promise<number>;
  c_result(): Promise<string>;
  c_refusal(): Promise<string>;
  c_eval_queue?(code: string): Promise<number>;
  c_pending_run?(): Promise<number>;
  /** Suspends until the evaluation that owns the interpreter returns.
   *  Resolves 1 when the interpreter is free, 0 on the deadline. */
  c_pending_wait?(timeoutMs: number): Promise<number>;
  c_pending_state?(): number;
  c_pending_rc?(): number;
  c_pending_result?(): string;
}

/* Return codes shared with tcldide-runtime.c. */
const EVAL_QUEUED = 101;
const PENDING_EMPTY = 0;
const PENDING_WAITING = 1;

const DEFAULT_QUEUE_TIMEOUT_MS = 15000;
const DEFAULT_QUEUE_POLL_MS = 8;

export function makeEval(bindings: TkEvalBindings): EvalAPI {
  const runTclAsync = async (code: string): Promise<string> => {
    const rc = await bindings.c_eval(code);
    const result = await bindings.c_result();
    if (rc !== 0) {
      /* A refused evaluation keeps the previous result in the slot, so
       * the reason comes from its own buffer. A real Tcl error leaves
       * that buffer empty and keeps its message in the result slot. */
      const refusal = await bindings.c_refusal();
      throw new TclError(refusal || result);
    }
    return result;
  };

  const runTcl = (code: string): string => {
    if (!_syncXhrSupported) {
      throw new Error(
        'runTcl: synchronous mode not available in this browser. ' +
        'Use runTclAsync instead.',
      );
    }

    let result: string;
    let error: unknown;
    let done = false;

    runTclAsync(code).then(
      (r) => { result = r; done = true; },
      (e) => { error = e; done = true; },
    );

    for (let spins = 0; !done && spins < 10000; spins++) {
      try {
        const xhr = new XMLHttpRequest();
        xhr.open('GET', 'data:text/plain,', false);
        xhr.send();
      } catch {
        break;
      }
    }

    if (!done) {
      throw new Error(
        'runTcl: synchronous wrapper did not resolve. ' +
        'This browser does not drain the microtask queue during ' +
        'sync XHR (Chrome/Edge). Use runTclAsync instead.',
      );
    }
    if (error) throw error;
    return result!;
  };

  const runTclQueued = async (
    code: string,
    options: QueuedEvalOptions = {},
  ): Promise<string> => {
    const timeoutMs = options.timeoutMs ?? DEFAULT_QUEUE_TIMEOUT_MS;
    const pollMs = options.pollMs ?? DEFAULT_QUEUE_POLL_MS;
    if (!bindings.c_eval_queue || !bindings.c_pending_run ||
        !bindings.c_pending_state || !bindings.c_pending_result) {
      return runTclAsync(code);
    }

    const rc = await bindings.c_eval_queue(code);
    if (rc !== EVAL_QUEUED) {
      const result = await bindings.c_result();
      if (rc !== 0) {
        const refusal = await bindings.c_refusal();
        throw new TclError(refusal || result);
      }
      return result;
    }

    /* The owning evaluation still holds the interpreter. Retry on the
     * caller's own stack: the held script may open a dialog, which needs
     * a stack that JSPI can suspend, and the rAF tick is not one.
     *
     * The usual path suspends in the wait core, which the owner wakes on
     * the turn it leaves the evaluation frame. A binding without that
     * entry falls back to the poll delay. */
    const deadline = performance.now() + timeoutMs;
    while (performance.now() < deadline) {
      const status = await bindings.c_pending_run();
      if (status !== PENDING_WAITING) {
        if (status === PENDING_EMPTY)
          throw new TclError('queued evaluation was lost before it ran');
        const pendingRc = bindings.c_pending_rc?.() ?? 0;
        const pendingResult = bindings.c_pending_result();
        if (pendingRc !== 0)
          throw new TclError(pendingResult || 'queued evaluation failed');
        return pendingResult;
      }
      const remaining = Math.ceil(deadline - performance.now());
      if (remaining <= 0) break;
      if (bindings.c_pending_wait) {
        await bindings.c_pending_wait(remaining);
      } else {
        await new Promise((resolve) => setTimeout(resolve, pollMs));
      }
    }
    throw new TclError(
      `queued evaluation did not get the interpreter within ${timeoutMs}ms`,
    );
  };

  return { runTcl, runTclAsync, runTclQueued };
}
