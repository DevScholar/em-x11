/**
 * launch-tk — boot the tcldide-runtime-tk wasm under em-x11.
 *
 * em-x11 is dynamically imported so the JS host (canvas, compositor,
 * input handlers, IME) is only fetched when Tk mode is requested.
 *
 * With JSPI, wasm exports that may suspend (emscripten_sleep) return
 * Promises. The loadWasm post-processing wraps every '_'-prefixed export
 * with WebAssembly.promising, so all cwrap-based calls now return
 * Promises. Callers must await.
 */

import type { EmX11 } from '../../../../src/index.js';
import type { EmscriptenModule } from '../../../../src/types/emscripten.js';

export interface LaunchConfig {
  indexURL?: string;
  glueURL?: string;
  wasmURL?: string;
  canvas?: HTMLCanvasElement;
  width?: number;
  height?: number;
  stdout: (m: string) => void;
  stderr: (m: string) => void;
}

export interface RuntimeBindings {
  c_eval(code: string): Promise<number>;
  c_eval_queue(code: string): Promise<number>;
  c_pending_run(): Promise<number>;
  c_pending_wait(): Promise<number>;
  c_pending_state(): number;
  c_pending_rc(): number;
  c_pending_result(): string;
  c_result(): Promise<string>;
  c_refusal(): Promise<string>;
  c_get_var(name: string): string | null;
  c_set_var(name: string, value: string): string | null;
}

export interface LaunchResult {
  emX11: EmX11;
  module: EmscriptenModule;
  bindings: RuntimeBindings;
  tclVersion: string;
  tkVersion: string;
}

interface CwrapModule {
  cwrap: (
    name: string,
    returnType: string | null,
    argTypes: string[],
    opts?: { async?: boolean },
  ) => (...args: unknown[]) => unknown;
}

export async function launchRuntimeTk(config: LaunchConfig): Promise<LaunchResult> {
  // Dynamic import — em-x11 JS is only fetched when Tk mode is requested
  const { createEmX11 } = await import('../../../../src/index.js');

  const indexURL = (config.indexURL ?? '/build/artifacts/tcldide-runtime-tk').replace(/\/+$/, '');
  const glueURL  = config.glueURL  ?? `${indexURL}/tcldide-runtime-tk.js`;
  const wasmURL  = config.wasmURL  ?? `${indexURL}/tcldide-runtime-tk.wasm`;

  const emX11 = await createEmX11({
    canvas: config.canvas,
    width: config.width,
    height: config.height,
    stdout: config.stdout,
    stderr: config.stderr,
  });

  const proc = emX11.child_process.spawn(glueURL, { wasmUrl: wasmURL });
  await proc.ready;
  const module = await proc.module;

  /* NOT an XIM bypass -- this hook sits ON the standard XIM ingress
   * path. em_x11_set_pending_key_text -> Xutf8LookupString is the
   * real protocol path; we only insert a UTF-8 -> CESU-8 transcode
   * in front of it because Tcl 8.6 (TCL_UTF_MAX=3) stores text as
   * CESU-8 surrogate pairs, and stock Tk's tkUnixKey.c TkpGetString
   * zero-converts XIM bytes -- so a 4-byte emoji from XIM lands in
   * Tk text storage with wrong stride, blowing up on backspace.
   *
   * See tcldide-runtime.c::tcldide_push_key_text for the full rationale.
   * The compatibility layer goes away when we move to Tcl/Tk 9.x. */
  const m = module as unknown as Record<string, unknown>;
  if (typeof m._tcldide_push_key_text === 'function') {
    m._em_x11_set_pending_key_text = m._tcldide_push_key_text;
  }

  const cwrap = (module as EmscriptenModule & CwrapModule).cwrap;
  const bindings: RuntimeBindings = {
    c_eval:    cwrap('tcldide_eval',    'number', ['string'],             { async: true }) as RuntimeBindings['c_eval'],
    c_eval_queue:   cwrap('tcldide_eval_queue',   'number', ['string'], { async: true }) as RuntimeBindings['c_eval_queue'],
    c_pending_run:  cwrap('tcldide_pending_run',  'number', [],         { async: true }) as RuntimeBindings['c_pending_run'],
    c_pending_wait: cwrap('tcldide_pending_wait', 'number', ['number'], { async: true }) as RuntimeBindings['c_pending_wait'],
    c_pending_state:  cwrap('tcldide_pending_state',  'number', []) as RuntimeBindings['c_pending_state'],
    c_pending_rc:     cwrap('tcldide_pending_rc',     'number', []) as RuntimeBindings['c_pending_rc'],
    c_pending_result: cwrap('tcldide_pending_result', 'string', []) as RuntimeBindings['c_pending_result'],
    c_result:  cwrap('tcldide_result',  'string', []),
    c_refusal: cwrap('tcldide_refusal', 'string', []),
    c_get_var: cwrap('tcldide_get_var', 'string', ['string'],             { async: false }) as RuntimeBindings['c_get_var'],
    c_set_var: cwrap('tcldide_set_var', 'string', ['string', 'string'],   { async: false }) as RuntimeBindings['c_set_var'],
  };

  const tclVersion = bindings.c_get_var('tcl_version') ?? '';
  const tkVersion  = bindings.c_get_var('tk_version')  ?? '';

  return {
    emX11,
    module,
    bindings,
    tclVersion,
    tkVersion,
  };
}
