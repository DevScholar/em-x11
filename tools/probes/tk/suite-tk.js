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

const KEY_PRESS = 2;
const KEY_RELEASE = 3;
const KEY_A = 0x61;
const KEY_B = 0x62;
const KEY_RETURN = 0xff0d;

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
  const refusalText = Module.cwrap('tcldide_refusal', 'string', []);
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

  /* Keys go through the same C bridge the browser host calls, so a lost
   * event and a misrouted event both surface as a dialog that never
   * returns. Staging the text first is what the tcldide runtime does for
   * a typed character: the C side hands it to Xutf8LookupString when the
   * KeyPress is processed. */
  const pushKey = (windowId, keysym, text) => {
    if (text) Module.ccall('tcldide_push_key_text', null, ['string'], [text]);
    pushEvent('em_x11_push_key_event', [KEY_PRESS, windowId, keysym, 0, 0, 0]);
    pushEvent('em_x11_push_key_event', [KEY_RELEASE, windowId, keysym, 0, 0, 0]);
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

  /* ---- a pipe channel keeps every byte the readiness probe consumes --- */
  /* Tcl waits in select() for the channel, the probe reads one byte to
   * answer because an Emscripten pipe rejects FIONREAD, and the handler
   * then reads the channel. A probe whose byte is returned by the read
   * wrap yields all five; one that drops it yields four. */
  {
    const code = [
      'lassign [chan pipe] reader writer',
      'fconfigure $reader -blocking 0',
      'fconfigure $writer -buffering none',
      'set ::probe_pipe_text ""',
      'set ::probe_pipe_done 0',
      'fileevent $reader readable [list apply {{chan} {',
      '  append ::probe_pipe_text [read $chan]',
      '  if {[string length $::probe_pipe_text] >= 5} { set ::probe_pipe_done 1 }',
      '}} $reader]',
      'after 40 [list apply {{chan} {',
      '  puts -nonewline $chan "hello"',
      '  flush $chan',
      '}} $writer]',
      'after 2000 {set ::probe_pipe_done 1}',
      'vwait ::probe_pipe_done',
      'fileevent $reader readable {}',
      'close $reader',
      'close $writer',
      'set ::probe_pipe_text',
    ].join('\n');
    const { rc, text } = await evaluate(code, 'pipe channel read', 8000);
    record('a pipe channel read keeps every probed byte',
      rc === 0 && text === 'hello', `rc=${rc} result=${JSON.stringify(text)}`);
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

  /* ---- timer flood mixed with real key input on a nested wait --------- */
  {
    const code = [
      'proc probe_keys_step {} {',
      '  incr ::probe_keys_flood',
      '  if {$::probe_keys_flood < 3000} {',
      '    after 0 probe_keys_step',
      '  }',
      '}',
      'proc probe_keys {} {',
      '  catch {destroy .probe_keys}',
      '  toplevel .probe_keys',
      '  wm geometry .probe_keys +80+120',
      '  entry .probe_keys.e -width 16',
      '  pack .probe_keys.e -padx 20 -pady 20',
      '  update idletasks',
      '  focus -force .probe_keys.e',
      '  bind .probe_keys.e <Return> {set ::probe_keys_done 1}',
      '  set ::probe_keys_done 0',
      '  set ::probe_keys_flood 0',
      '  after 0 probe_keys_step',
      '  set ::probe_keys_geom [list [winfo id .probe_keys] \\',
      '    [winfo width .probe_keys] [winfo height .probe_keys] \\',
      '    [winfo rootx .probe_keys] [winfo rooty .probe_keys]]',
      '  tkwait variable ::probe_keys_done',
      '  set ::probe_keys_text [.probe_keys.e get]',
      '  destroy .probe_keys',
      '  return $::probe_keys_text',
      '}',
      'probe_keys',
    ].join('\n');

    const ticksBefore = pumpTicks();
    const refusalsBefore = pumpRefusals();
    const eventsBefore = pumpEvents();
    const running = evalAsync(code).then((rc) => ({ rc, text: resultText() }));
    const geometry = await waitForGeometry('probe_keys_geom', 5000);

    if (!geometry) {
      let detail = 'key window never appeared';
      try {
        const outcome = await withTimeout(running, 1500, 'key dialog');
        detail += `; eval rc=${outcome.rc} result=${JSON.stringify(outcome.text)}`;
      } catch (error) {
        detail += `; eval still running (${String(error)})`;
      }
      record('key presses reach the focused entry during the flood', false, detail);
    } else {
      /* Sit inside the wait while after-0 callbacks keep firing. The
       * flood must not hand the outer pump a chance to dispatch. */
      await sleep(180);
      record('dialog keeps loop ownership during a timer flood',
        pumpTicks() > ticksBefore &&
          pumpRefusals() > refusalsBefore &&
          pumpEvents() === eventsBefore,
        `ticks ${ticksBefore}->${pumpTicks()} refusals ${refusalsBefore}->${pumpRefusals()} events ${eventsBefore}->${pumpEvents()}`);

      pushKey(geometry.id, KEY_A, 'a');
      pushKey(geometry.id, KEY_B, 'b');
      pushKey(geometry.id, KEY_RETURN);

      try {
        const outcome = await withTimeout(running, 6000, 'key dialog');
        const flood = Number(getVar('probe_keys_flood') ?? '0');
        record('key presses reach the focused entry during the flood',
          outcome.rc === 0 && outcome.text === 'ab',
          `result=${JSON.stringify(outcome.text)} rc=${outcome.rc} flood=${flood} window=${geometry.width}x${geometry.height}`);
        record('flood and input share one bounded drain budget',
          pumpMaxBatch() <= BATCH_BUDGET && flood > 0,
          `max batch=${pumpMaxBatch()} budget=${BATCH_BUDGET} flood=${flood}`);
      } catch (error) {
        record('key presses reach the focused entry during the flood', false, String(error));
      }
    }
  }

  /* ---- a second dialog must not take ownership from the first --------- */
  {
    const code = [
      'proc probe_nested_b {} {',
      '  toplevel .dlg_b -bg #ffffff',
      '  wm geometry .dlg_b +260+240',
      '  button .dlg_b.ok -text B -padx 50 -pady 24 -command {set ::dlg_b 1}',
      '  pack .dlg_b.ok -padx 20 -pady 20',
      '  update idletasks',
      '  set ::dlg_b 0',
      '  set ::probe_nested_b_geom [list [winfo id .dlg_b.ok] \\',
      '    [winfo width .dlg_b.ok] [winfo height .dlg_b.ok] \\',
      '    [winfo rootx .dlg_b.ok] [winfo rooty .dlg_b.ok]]',
      '  tkwait variable ::dlg_b',
      '  destroy .dlg_b',
      '  set ::probe_nested_b_done 1',
      '}',
      'proc probe_nested {} {',
      '  catch {destroy .dlg_a}',
      '  toplevel .dlg_a -bg #ffffff',
      '  wm geometry .dlg_a +40+60',
      '  button .dlg_a.ok -text A -padx 50 -pady 24 -command {set ::dlg_a 1}',
      '  pack .dlg_a.ok -padx 20 -pady 20',
      '  update idletasks',
      '  set ::dlg_a 0',
      '  set ::dlg_b 0',
      '  set ::probe_nested_b_done 0',
      '  set ::probe_nested_b_geom ""',
      '  set ::probe_nested_a_geom [list [winfo id .dlg_a.ok] \\',
      '    [winfo width .dlg_a.ok] [winfo height .dlg_a.ok] \\',
      '    [winfo rootx .dlg_a.ok] [winfo rooty .dlg_a.ok]]',
      '  after 120 probe_nested_b',
      '  tkwait variable ::dlg_a',
      '  destroy .dlg_a',
      '  return $::probe_nested_b_done',
      '}',
      'probe_nested',
    ].join('\n');

    const ticksBefore = pumpTicks();
    const refusalsBefore = pumpRefusals();
    const eventsBefore = pumpEvents();
    let settled = false;
    const running = evalAsync(code).then((rc) => {
      settled = true;
      return { rc, text: resultText() };
    });

    const geomA = await waitForGeometry('probe_nested_a_geom', 5000);
    const geomB = await waitForGeometry('probe_nested_b_geom', 5000);

    if (!geomA || !geomB) {
      let detail = `first=${JSON.stringify(geomA)} second=${JSON.stringify(geomB)}`;
      try {
        const outcome = await withTimeout(running, 1500, 'nested dialogs');
        detail += `; eval rc=${outcome.rc} result=${JSON.stringify(outcome.text)}`;
      } catch (error) {
        detail += `; eval still running (${String(error)})`;
      }
      record('both dialogs complete in nesting order', false, detail);
    } else {
      /* B is now waiting inside A's wait. The outer pump must still be
       * refused, and A must stay blocked after B is satisfied. */
      await sleep(120);
      record('nested dialog keeps the outer wait owned',
        pumpTicks() > ticksBefore &&
          pumpRefusals() > refusalsBefore &&
          pumpEvents() === eventsBefore,
        `ticks ${ticksBefore}->${pumpTicks()} refusals ${refusalsBefore}->${pumpRefusals()} events ${eventsBefore}->${pumpEvents()}`);

      clickAt(geomB);
      await sleep(180);
      record('first wait survives the nested dialog',
        !settled,
        `settled=${settled} second-button=${geomB.width}x${geomB.height}`);

      clickAt(geomA);
      try {
        const outcome = await withTimeout(running, 6000, 'nested dialogs');
        record('both dialogs complete in nesting order',
          outcome.rc === 0 && outcome.text === '1',
          `result=${JSON.stringify(outcome.text)} rc=${outcome.rc}`);
        record('nested waits stay inside the drain budget',
          pumpMaxBatch() <= BATCH_BUDGET,
          `max batch=${pumpMaxBatch()} budget=${BATCH_BUDGET}`);
      } catch (error) {
        record('both dialogs complete in nesting order', false, String(error));
      }
    }
  }

  /* ---- evaluation owner lock against a real tk_messageBox ------------- */
  /* The frame stack is read from C rather than inferred from timing, so a
   * lock that is held or released at the wrong moment fails here even when
   * the dialog still returns. */
  const loopDepth = Module.cwrap('em_x11_loop_depth', 'number', []);
  const isEvaluating = Module.cwrap('em_x11_loop_is_evaluating', 'number', []);
  const queueEval = Module.cwrap('tcldide_eval_queue', 'number', ['string'], { async: true });
  const pendingRun = Module.cwrap('tcldide_pending_run', 'number', [], { async: true });
  const pendingState = Module.cwrap('tcldide_pending_state', 'number', []);
  const pendingRc = Module.cwrap('tcldide_pending_rc', 'number', []);
  const pendingResult = Module.cwrap('tcldide_pending_result', 'string', []);
  const pendingWait = Module.cwrap('tcldide_pending_wait', 'number', ['number'], { async: true });

  {
    record('the owner lock is free before any evaluation',
      isEvaluating() === 0 && loopDepth() <= 1,
      `evaluating=${isEvaluating()} depth=${loopDepth()}`);

    /* Seed the result slot with a known value. A refusal must leave this
     * text in place, which is the whole point of the separate refusal
     * buffer. */
    const seed = await evaluate('expr {11 * 13}', 'seed result');

    const code = [
      'proc probe_lock_box {} {',
      '  set saved_scaling [tk scaling]',
      '  tk scaling 2.0',
      '  set saved_padding [ttk::style configure TButton -padding]',
      '  ttk::style configure TButton -padding {28 14}',
      '  update idletasks',
      '  set ::probe_lock_geom ""',
      '  set ::probe_lock_answer ""',
      '  set ::probe_lock_closed 0',
      '  set code [catch {',
      '    after 120 {',
      '      if {[winfo exists .__tk__messagebox.ok]} {',
      '        set ::probe_lock_geom [list [winfo id .__tk__messagebox.ok] \\',
      '          [winfo width .__tk__messagebox.ok] [winfo height .__tk__messagebox.ok] \\',
      '          [winfo rootx .__tk__messagebox.ok] [winfo rooty .__tk__messagebox.ok]]',
      '      }',
      '    }',
      '    set ::probe_lock_answer [tk_messageBox -type okcancel \\',
      '      -message "owner lock" -default ok]',
      '  } answer opts]',
      '  set ::probe_lock_closed 1',
      '  catch {ttk::style configure TButton -padding $saved_padding}',
      '  tk scaling $saved_scaling',
      '  update idletasks',
      '  if {$code} { return -options $opts $answer }',
      '  return $answer',
      '}',
      'probe_lock_box',
    ].join('\n');

    let settled = false;
    const running = evalAsync(code).then((rc) => {
      settled = true;
      return { rc, text: resultText() };
    });

    const geometry = await waitForGeometry('probe_lock_geom', 6000);
    if (!geometry) {
      let detail = 'tk_messageBox button never appeared';
      try {
        const outcome = await withTimeout(running, 1500, 'lock dialog');
        detail += `; eval rc=${outcome.rc} result=${JSON.stringify(outcome.text)}`;
      } catch (error) {
        detail += `; eval still running (${String(error)})`;
      }
      record('an evaluation holds the owner lock while it waits in tk_messageBox',
        false, detail);
      record('a second evaluation is refused while the dialog waits', false, 'no dialog to wait on');
      record('a refused evaluation leaves the previous result untouched', false, 'no dialog to wait on');
      record('the refused entry leaves the suspended interpreter alone', false, 'no dialog to wait on');
      record('a second evaluation is held while the dialog waits', false, 'no dialog to wait on');
      record('a second held script is refused until the first runs', false, 'no dialog to wait on');
      record('a queued evaluation stays suspended while the interpreter is held', false, 'no dialog to wait on');
      record('the eval release wakes the queued evaluation', false, 'no dialog to wait on');
      record('the held evaluation runs once the dialog closes', false, 'no dialog to wait on');
      record('tk_messageBox returns the clicked button under the owner lock', false, 'no dialog to wait on');
      record('the owner lock is released when the dialog closes', false, 'no dialog to wait on');
      record('evaluation works again once the lock is released', false, 'no dialog to wait on');
      await withTimeout(running.catch(() => {}), 3000, 'lock dialog').catch(() => {});
    } else {
      await sleep(80);
      record('an evaluation holds the owner lock while it waits in tk_messageBox',
        isEvaluating() === 1 && loopDepth() >= 1 && !settled &&
          geometry.width >= 60 && geometry.height >= 30,
        `evaluating=${isEvaluating()} depth=${loopDepth()} settled=${settled} button=${geometry.width}x${geometry.height}`);

      const refused = await evaluate('set probe_lock_second 2', 'second eval', 4000);
      record('a second evaluation is refused while the dialog waits',
        refused.rc === 1 &&
          refusalText().startsWith('tcldide: another evaluation is already running'),
        `rc=${refused.rc} refusal=${JSON.stringify(refusalText())} elapsed=${refused.elapsed.toFixed(0)}ms`);

      record('a refused evaluation leaves the previous result untouched',
        seed.text === '143' && refused.text === seed.text,
        `seeded=${JSON.stringify(seed.text)} slot=${JSON.stringify(refused.text)}`);

      const secondVar = getVar('probe_lock_second') ?? '';
      record('the refused entry leaves the suspended interpreter alone',
        secondVar === '' && !settled && isEvaluating() === 1,
        `probe_lock_second=${JSON.stringify(secondVar)} settled=${settled} evaluating=${isEvaluating()}`);

      /* A host that reads dialog state has to be able to run the read
       * later. The queue holds the script and a second request finds the
       * queue full instead of overwriting it. */
      const queuedRc = await withTimeout(
        queueEval('set probe_lock_queued 2'), 4000, 'queued eval');
      record('a second evaluation is held while the dialog waits',
        queuedRc === 101 && pendingState() === 1 && !settled,
        `rc=${queuedRc} state=${pendingState()} settled=${settled}`);
      const queueFullRc = await withTimeout(
        queueEval('set probe_lock_queued 3'), 4000, 'second queued eval');
      record('a second held script is refused until the first runs',
        queueFullRc === 102 && pendingState() === 1,
        `rc=${queueFullRc} state=${pendingState()}`);

      /* A queued evaluation can sleep on the release instead of polling
       * for it. It must stay suspended while the dialog owns the
       * interpreter and come back on the turn the owner returns. */
      let releaseSeen = false;
      const releaseWaitStart = performance.now();
      const releaseWait = pendingWait(6000).then((status) => {
        releaseSeen = true;
        return { status, at: performance.now() };
      });
      await sleep(80);
      record('a queued evaluation stays suspended while the interpreter is held',
        !releaseSeen && pendingState() === 1,
        `released=${releaseSeen} state=${pendingState()}`);

      clickAt(geometry);
      try {
        const outcome = await withTimeout(running, 6000, 'lock dialog');
        record('tk_messageBox returns the clicked button under the owner lock',
          outcome.rc === 0 && outcome.text === 'ok',
          `rc=${outcome.rc} result=${JSON.stringify(outcome.text)} button=${geometry.width}x${geometry.height} at +${geometry.rootX}+${geometry.rootY}`);
      } catch (error) {
        record('tk_messageBox returns the clicked button under the owner lock', false,
          String(error));
      }

      let release = null;
      try {
        release = await withTimeout(releaseWait, 6000, 'eval release wait');
      } catch (error) {
        record('the eval release wakes the queued evaluation', false, String(error));
      }
      if (release) {
        record('the eval release wakes the queued evaluation',
          release.status === 1 && release.at - releaseWaitStart < 3000,
          `status=${release.status} afterStart=${(release.at - releaseWaitStart).toFixed(1)}ms`);
      }

      /* The held script runs only after the owner returns, on this stack,
       * so a held dialog could still suspend. */
      let runStatus = 1;
      const runDeadline = performance.now() + 2000;
      while (performance.now() < runDeadline && runStatus === 1) {
        runStatus = await pendingRun();
        if (runStatus === 1) await sleep(8);
      }
      record('the held evaluation runs once the dialog closes',
        runStatus === 2 && pendingRc() === 0 && pendingResult() === '2' &&
          (getVar('probe_lock_queued') ?? '') === '2',
        `status=${runStatus} rc=${pendingRc()} result=${JSON.stringify(pendingResult())} var=${JSON.stringify(getVar('probe_lock_queued'))}`);

      record('the owner lock is released when the dialog closes',
        isEvaluating() === 0 && loopDepth() <= 1,
        `evaluating=${isEvaluating()} depth=${loopDepth()}`);

      const after = await evaluate('set probe_lock_after 7', 'post-lock eval', 4000);
      record('evaluation works again once the lock is released',
        after.rc === 0 && after.text === '7',
        `rc=${after.rc} result=${JSON.stringify(after.text)}`);
    }
  }

  /* ---- the same lock without a dialog, on a suspended vwait ----------- */
  {
    const code = [
      'proc probe_lock_plain {} {',
      '  set ::probe_lock_timer 0',
      '  after 400 {set ::probe_lock_timer 1}',
      '  vwait ::probe_lock_timer',
      '  return done',
      '}',
      'probe_lock_plain',
    ].join('\n');

    let settled = false;
    const running = evalAsync(code).then((rc) => {
      settled = true;
      return { rc, text: resultText() };
    });

    await sleep(60);
    const refused = await evaluate('set probe_lock_timer_second 1', 'vwait second eval', 4000);
    record('a suspended vwait owns the lock the same way a dialog does',
      !settled && refused.rc === 1 &&
        refusalText().startsWith('tcldide: another evaluation is already running'),
      `settled=${settled} evaluating=${isEvaluating()} rc=${refused.rc} refusal=${JSON.stringify(refusalText())} slot=${JSON.stringify(refused.text)}`);

    try {
      const outcome = await withTimeout(running, 5000, 'plain lock eval');
      record('the owning evaluation still finishes and drops its frame',
        outcome.rc === 0 && outcome.text === 'done' && isEvaluating() === 0,
        `rc=${outcome.rc} result=${JSON.stringify(outcome.text)} evaluating=${isEvaluating()} depth=${loopDepth()}`);
    } catch (error) {
      record('the owning evaluation still finishes and drops its frame', false, String(error));
    }
  }

  /* ---- the runtime still answers after the nested loops --------------- */
  {
    const { rc, text } = await evaluate('set probe_after 5', 'post-dialog eval');
    record('evaluation still works after the dialogs', rc === 0 && text === '5',
      `rc=${rc} result=${text}`);
  }

  return { results, lines };
}
