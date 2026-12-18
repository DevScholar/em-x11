/*
 * Tk dialog suite.
 *
 * Boots the real tcldide-runtime-tk wasm (Tcl + Tk + em-x11), drives
 * tkwait and tk_messageBox, and asserts that a real X button press
 * reaches the dialog while the outer animation-frame pump keeps
 * running. The press is injected through em-x11's ordinary input
 * bridge, the same entry the browser host uses, so a stolen event and
 * a lost event both show up as a dialog that never returns.
 *
 * The suite is context agnostic so the same ten checks run on the page
 * and inside a Worker. The caller supplies a canvas (or nothing, when
 * no Host is attached) and receives the raw results.
 */

const RUNTIME_URL = '/apps/tcldide/build/artifacts/tcldide-runtime-tk/tcldide-runtime-tk.js';

const BUTTON_PRESS = 4;
const BUTTON_RELEASE = 5;

const BATCH_BUDGET = 128;

function sleep(ms) {
  return new Promise((resolve) => setTimeout(resolve, ms));
}

function withTimeout(promise, ms, label) {
  return Promise.race([
    promise,
    sleep(ms).then(() => {
      throw new Error(`${label} did not finish within ${ms}ms`);
    }),
  ]);
}

/* Parses the geometry list a Tcl helper publishes: id, width, height,
 * rootx, rooty. */
function parseGeometry(text) {
  if (!text) return null;
  const parts = text.trim().split(/\s+/).map(Number);
  if (parts.length !== 5 || parts.some((value) => !Number.isFinite(value))) {
    return null;
  }
  return { id: parts[0], width: parts[1], height: parts[2], rootX: parts[3], rootY: parts[4] };
}

/**
 * @param options.canvas  OffscreenCanvas or HTMLCanvasElement, optional
 * @param options.onLine  called for every line of output
 * @param options.prefix  prepended to every check name, e.g. "worker"
 * @returns {Promise<{results: {name: string, ok: boolean, detail: string}[], lines: string[]}>}
 */
export async function runTkSuite(options = {}) {
  const prefix = options.prefix ? `${options.prefix}: ` : '';
  const lines = [];
  const results = [];

  const log = (line) => {
    lines.push(line);
    if (options.onLine) options.onLine(line);
  };
  const record = (name, ok, detail) => {
    const full = prefix + name;
    results.push({ name: full, ok, detail });
    log(`${ok ? 'PASS' : 'FAIL'} ${full} -- ${detail}`);
  };

  if (typeof WebAssembly.promising !== 'function' ||
      typeof WebAssembly.Suspending !== 'function') {
    record('JSPI available', false, 'WebAssembly.promising missing, no suspension possible');
    return { results, lines };
  }

  /* Two ways to get the Module. The default boots the glue directly,
   * which is the shortest path to the wasm and the one used for the
   * page and Worker runs. The `boot` override lets the application
   * path hand in a Module it already owns, so the same checks run on
   * the exact instance createEmX11 + child_process.spawn produced. */
  let Module;
  if (options.boot) {
    ({ Module } = await options.boot({ log }));
  } else {
    const factory = (await import(RUNTIME_URL)).default;
    const runtimeDir = RUNTIME_URL.slice(0, RUNTIME_URL.lastIndexOf('/'));
    const moduleOptions = {
      /* The page lives outside the artifact directory, so the preload
       * bundle and wasm have to be located next to the glue JS. */
      locateFile: (path) => `${runtimeDir}/${path}`,
      print: (text) => log(`[stdout] ${text}`),
      printErr: (text) => log(`[stderr] ${text}`),
    };
    if (options.canvas) moduleOptions.canvas = options.canvas;

    Module = await factory(moduleOptions);
  }

  const evalAsync = Module.cwrap('tcldide_eval', 'number', ['string'], { async: true });
  const resultText = Module.cwrap('tcldide_result', 'string', []);
  const getVar = Module.cwrap('tcldide_get_var', 'string', ['string']);
  const pumpTicks = Module.cwrap('tcldide_pump_ticks', 'number', []);
  const pumpRefusals = Module.cwrap('tcldide_pump_refusals', 'number', []);
  const pumpEvents = Module.cwrap('tcldide_pump_events', 'number', []);
  const pumpMaxBatch = Module.cwrap('tcldide_pump_max_batch', 'number', []);

  const pushEvent = (name, args) =>
    Module.ccall(name, null, args.map(() => 'number'), args);

  const evaluate = async (code, label, timeoutMs = 8000) => {
    const started = performance.now();
    const rc = await withTimeout(evalAsync(code), timeoutMs, label);
    return { rc, text: resultText(), elapsed: performance.now() - started };
  };

  const clickAt = (geometry, state = 0) => {
    const x = Math.round(geometry.width / 2);
    const y = Math.round(geometry.height / 2);
    const rootX = geometry.rootX + x;
    const rootY = geometry.rootY + y;
    /* Motion first: em-x11 builds its sprite trace from pointer
     * positions, and delivery without a trace is dropped. */
    pushEvent('em_x11_push_motion_event', [geometry.id, x, y, rootX, rootY, state]);
    pushEvent('em_x11_push_button_event', [BUTTON_PRESS, geometry.id, x, y, rootX, rootY, 1, state]);
    pushEvent('em_x11_push_button_event', [BUTTON_RELEASE, geometry.id, x, y, rootX, rootY, 1, state]);
  };

  const waitForGeometry = async (name, timeoutMs) => {
    const deadline = performance.now() + timeoutMs;
    while (performance.now() < deadline) {
      const geometry = parseGeometry(getVar(name));
      if (geometry) return geometry;
      await sleep(20);
    }
    return null;
  };

  /* ---- boot ---------------------------------------------------------- */
  const tclVersion = getVar('tcl_version') ?? '';
  const tkVersion = getVar('tk_version') ?? '';
  record('runtime boots with Tk', tclVersion !== '' && tkVersion !== '',
    `tcl=${tclVersion} tk=${tkVersion}`);

  /* ---- plain evaluation ---------------------------------------------- */
  {
    const { rc, text } = await evaluate('expr {6 * 7}', 'plain eval');
    record('plain eval runs', rc === 0 && text === '42', `rc=${rc} result=${text}`);
  }

  /* ---- nested loop driven by a timer --------------------------------- */
  {
    const code = [
      'proc probe_timer {} {',
      '  set ::probe_timer_done 0',
      '  after 60 {set ::probe_timer_done 1}',
      '  vwait ::probe_timer_done',
      '  return $::probe_timer_done',
      '}',
      'probe_timer',
    ].join('\n');
    const { rc, text, elapsed } = await evaluate(code, 'vwait timer');
    record('vwait returns after a timer', rc === 0 && text === '1' && elapsed >= 45,
      `rc=${rc} result=${text} elapsed=${elapsed.toFixed(0)}ms`);
  }

  /* ---- tkwait on window destruction ---------------------------------- */
  {
    const code = [
      'proc probe_tkwait {} {',
      '  toplevel .probe_tkwait',
      '  wm geometry .probe_tkwait +400+320',
      '  label .probe_tkwait.l -text waiting',
      '  pack .probe_tkwait.l -padx 20 -pady 20',
      '  update idletasks',
      '  after 60 {destroy .probe_tkwait}',
      '  tkwait window .probe_tkwait',
      '  return gone',
      '}',
      'probe_tkwait',
    ].join('\n');
    const { rc, text } = await evaluate(code, 'tkwait window');
    record('tkwait window returns when the window is destroyed',
      rc === 0 && text === 'gone', `rc=${rc} result=${text}`);
  }

  /* ---- a dialog button that is only reachable through a real click ---- */
  {
    const code = [
      'proc probe_dialog {} {',
      '  catch {destroy .probe_dialog}',
      '  toplevel .probe_dialog -bg #ffffff',
      '  wm geometry .probe_dialog +40+60',
      '  button .probe_dialog.ok -text OK -padx 60 -pady 30 \\',
      '    -command {set ::probe_dialog_pressed 1}',
      '  pack .probe_dialog.ok -padx 30 -pady 30',
      '  update idletasks',
      '  set ::probe_dialog_pressed 0',
      '  set ::probe_dialog_geom [list [winfo id .probe_dialog.ok] \\',
      '    [winfo width .probe_dialog.ok] [winfo height .probe_dialog.ok] \\',
      '    [winfo rootx .probe_dialog.ok] [winfo rooty .probe_dialog.ok]]',
      '  tkwait variable ::probe_dialog_pressed',
      '  destroy .probe_dialog',
      '  return pressed',
      '}',
      'probe_dialog',
    ].join('\n');

    const ticksBefore = pumpTicks();
    const refusalsBefore = pumpRefusals();
    const eventsBefore = pumpEvents();
    const running = evalAsync(code).then((rc) => ({ rc, text: resultText() }));
    const geometry = await waitForGeometry('probe_dialog_geom', 5000);
    if (!geometry) {
      let detail = 'dialog geometry never appeared';
      try {
        const outcome = await withTimeout(running, 1500, 'dialog');
        detail += `; eval rc=${outcome.rc} result=${JSON.stringify(outcome.text)}`;
      } catch (error) {
        detail += `; eval still running (${String(error)})`;
      }
      record('tkwait sees a click on the dialog button', false, detail);
    } else {
      /* Sit inside the blocked wait long enough for several animation
       * frames, then read the pump counters. The outer pump must have
       * run and refused, not quietly dispatched the dialog's events. */
      await sleep(150);
      record('outer pump is refused while the dialog owns the loop',
        pumpTicks() > ticksBefore &&
          pumpRefusals() > refusalsBefore &&
          pumpEvents() === eventsBefore,
        `ticks ${ticksBefore}->${pumpTicks()} refusals ${refusalsBefore}->${pumpRefusals()} events ${eventsBefore}->${pumpEvents()}`);

      clickAt(geometry);
      try {
        const outcome = await withTimeout(running, 5000, 'dialog tkwait');
        record('tkwait sees a click on the dialog button', outcome.text === 'pressed',
          `result=${outcome.text} rc=${outcome.rc} button=${geometry.width}x${geometry.height} at +${geometry.rootX}+${geometry.rootY}`);
      } catch (error) {
        record('tkwait sees a click on the dialog button', false, String(error));
      }
    }
  }

  /* ---- tk_messageBox -------------------------------------------------- */
  {
    const code = [
      'proc probe_msgbox {} {',
      '  set ::probe_msg_geom ""',
      '  after 120 {',
      '    if {[winfo exists .__tk__messagebox.ok]} {',
      '      set ::probe_msg_geom [list [winfo id .__tk__messagebox.ok] \\',
      '        [winfo width .__tk__messagebox.ok] [winfo height .__tk__messagebox.ok] \\',
      '        [winfo rootx .__tk__messagebox.ok] [winfo rooty .__tk__messagebox.ok]]',
      '    }',
      '  }',
      '  set answer [tk_messageBox -type okcancel -message "probe" -default ok]',
      '  return $answer',
      '}',
      'probe_msgbox',
    ].join('\n');

    const running = evalAsync(code).then((rc) => ({ rc, text: resultText() }));
    const geometry = await waitForGeometry('probe_msg_geom', 6000);
    if (!geometry) {
      record('tk_messageBox returns the clicked button', false, 'message box geometry never appeared');
      await withTimeout(running.catch(() => {}), 3000, 'message box').catch(() => {});
    } else {
      await sleep(80);
      clickAt(geometry);
      try {
        const outcome = await withTimeout(running, 6000, 'tk_messageBox');
        record('tk_messageBox returns the clicked button', outcome.text === 'ok',
          `result=${outcome.text} button=${geometry.width}x${geometry.height} at +${geometry.rootX}+${geometry.rootY}`);
      } catch (error) {
        record('tk_messageBox returns the clicked button', false, String(error));
      }
    }
  }

  /* ---- a zero-delay timer flood stays inside the per-round budget ---- */
  {
    const code = [
      'proc probe_flood_step {} {',
      '  incr ::probe_flood_count',
      '  if {$::probe_flood_count < 4000} {',
      '    after 0 probe_flood_step',
      '  }',
      '}',
      'proc probe_flood {} {',
      '  set ::probe_flood_count 0',
      '  set ::probe_flood_done 0',
      '  after 0 probe_flood_step',
      '  after 300 {set ::probe_flood_done 1}',
      '  vwait ::probe_flood_done',
      '  return $::probe_flood_count',
      '}',
      'probe_flood',
    ].join('\n');
    const { rc, text, elapsed } = await evaluate(code, 'timer flood', 15000);
    const count = Number(text);
    record('timer flood still returns from vwait',
      rc === 0 && count > 0 && elapsed < 12000,
      `rc=${rc} fired=${text} elapsed=${elapsed.toFixed(0)}ms`);
    record('one drain never exceeds the batch budget',
      pumpMaxBatch() <= BATCH_BUDGET,
      `max batch=${pumpMaxBatch()} budget=${BATCH_BUDGET}`);
  }

  /* ---- the runtime still answers after the nested loops --------------- */
  {
    const { rc, text } = await evaluate('set probe_after 5', 'post-dialog eval');
    record('evaluation still works after the dialogs', rc === 0 && text === '5',
      `rc=${rc} result=${text}`);
  }

  return { results, lines };
}
