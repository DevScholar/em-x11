/**
 * Screen resize and twm + Tk cooperation probe.
 *
 * Boots one Host with autoResize, starts twm, loads the C protocol probe
 * as a second client and then drives a Tk toplevel through twm's title
 * bar. Checks:
 *
 *   - autoResize follows the viewport at boot
 *   - root ConfigureNotify and RRScreenChangeNotify reach a client
 *   - the same RandR event reaches twm
 *   - XQueryTree parent chain ends at the root
 *   - XTranslateCoordinates agrees with the twm frame origin
 *   - autoResize follows a viewport change after boot
 *   - a twm drag moves the Tk frame, the heartbeat keeps counting and
 *     winfo rootx/rooty agree with the frame position
 *
 * The page posts its verdict to /__result, same as the other probes.
 */

import { createEmX11 } from '../../../src/index.js';
import { launchTwm } from '../../../src/runtime/twm-launch.js';

interface Check {
  name: string;
  ok: boolean;
  detail: string;
}

interface CcallSurface {
  ccall(name: string, returnType: string | null, argTypes: string[], args: unknown[]): unknown;
}

const PROBE_DIR = '/build/artifacts/screen-probe';
const TK_URL = '/apps/tcldide/build/artifacts/tcldide-runtime-tk/tcldide-runtime-tk.js';
const BUTTON1_MASK = 1 << 8;

const lines: string[] = [];
const results: Check[] = [];
const out = document.getElementById('out') as HTMLPreElement;
const summary = document.getElementById('summary') as HTMLElement;
const canvas = document.getElementById('canvas-a') as HTMLCanvasElement;
const container = document.getElementById('screen-a') as HTMLElement;
const canvasB = document.getElementById('canvas-b') as HTMLCanvasElement;
const containerB = document.getElementById('screen-b') as HTMLElement;

function render(): void {
  out.textContent = lines.join('\n');
}

function log(line: string): void {
  lines.push(line);
  render();
}

function record(name: string, ok: boolean, detail: string): void {
  results.push({ name, ok, detail });
  log(`${ok ? 'PASS' : 'FAIL'} ${name} -- ${detail}`);
}

function sleep(ms: number): Promise<void> {
  return new Promise((resolve) => setTimeout(resolve, ms));
}

function numberFrom(module: CcallSurface, name: string): number {
  return Number(module.ccall(name, 'number', [], []));
}

async function waitForValue<T>(
  read: () => T | null,
  timeoutMs: number,
  stepMs = 25,
): Promise<T | null> {
  const deadline = performance.now() + timeoutMs;
  while (performance.now() < deadline) {
    const value = read();
    if (value !== null) return value;
    await sleep(stepMs);
  }
  return null;
}

function withTimeout<T>(promise: Promise<T>, ms: number, label: string): Promise<T> {
  return Promise.race([
    promise,
    sleep(ms).then(() => {
      throw new Error(`${label} did not finish within ${ms}ms`);
    }),
  ]);
}

interface TkGeometry {
  id: number;
  width: number;
  height: number;
  rootX: number;
  rootY: number;
}

function parseGeometry(text: string | undefined | null): TkGeometry | null {
  const parts = (text ?? '').trim().split(/\s+/).map(Number);
  if (parts.length !== 5 || parts.some((value) => !Number.isFinite(value))) {
    return null;
  }
  return {
    id: parts[0],
    width: parts[1],
    height: parts[2],
    rootX: parts[3],
    rootY: parts[4],
  };
}

async function main(): Promise<void> {
  const emX11 = await createEmX11({
    canvas,
    container,
    width: canvas.width,
    height: canvas.height,
    autoResize: true,
    stdout: (line) => log(`[host] ${line}`),
    stderr: (line) => log(`[host:err] ${line}`),
    loaderCache: 'bypass',
  });
  const host = emX11._host;
  const containerWidth = container.clientWidth;
  const containerHeight = container.clientHeight;
  log(
    `host up, container ${containerWidth}x${containerHeight}, ` +
      `screen ${emX11.display.width}x${emX11.display.height}`,
  );

  record(
    'autoResize follows the screen container at boot',
    emX11.display.width === containerWidth &&
      emX11.display.height === containerHeight &&
      canvas.width === containerWidth &&
      canvas.height === containerHeight,
    `screen=${emX11.display.width}x${emX11.display.height} ` +
      `canvas=${canvas.width}x${canvas.height} container=${containerWidth}x${containerHeight}`,
  );

  /* ---- twm ----------------------------------------------------------- */
  /* launchTwm stages the twmrc that turns on RandomPlacement. Without it
   * twm blocks in interactive placement and never finishes managing the
   * first client, which looks like a dead event loop from here. */
  const twm = await launchTwm(emX11, { artifactBase: '/build/artifacts/twm' });
  const twmModule = (await twm.module) as unknown as CcallSurface;
  const redirect = await emX11.display.waitForSubstructureRedirect(
    emX11.display.rootWindowId,
    8000,
  );
  record('twm arms substructure redirect on the root', redirect > 0, `win=0x${redirect.toString(16)}`);

  /* ---- C protocol probe ---------------------------------------------- */
  const probeFactory = (
    (await import(/* @vite-ignore */ `${PROBE_DIR}/screen-probe.js`)) as {
      default: (options: Record<string, unknown>) => Promise<CcallSurface>;
    }
  ).default;
  const probe = await probeFactory({
    ...emX11.moduleOverrides,
    thisProgram: 'screen-probe',
    locateFile: (path: string) => `${PROBE_DIR}/${path}`,
  });
  const setup = numberFrom(probe, 'probe_screen_setup');
  const probeWindow = numberFrom(probe, 'probe_screen_window_id');
  const rootWindow = numberFrom(probe, 'probe_screen_root_id');
  record(
    'the protocol probe opens its own connection',
    setup === 1 && probeWindow !== 0 && rootWindow !== 0,
    `setup=${setup} win=0x${probeWindow.toString(16)} root=0x${rootWindow.toString(16)}`,
  );

  const frameId = await waitForValue(() => {
    const parent = host.getWindowParent(probeWindow);
    return parent !== 0 && parent !== rootWindow ? parent : null;
  }, 8000);
  record(
    'twm reparents the probe window into a frame',
    frameId !== null,
    `parent=0x${(frameId ?? 0).toString(16)}`,
  );

  const randrMajor = numberFrom(probe, 'probe_screen_randr_major');
  const randrMinor = numberFrom(probe, 'probe_screen_randr_minor');
  record(
    'XRRQueryVersion reports the implemented 1.0 subset',
    randrMajor === 1 && randrMinor === 0,
    `${randrMajor}.${randrMinor}`,
  );

  /* ---- display.resize reaches events, twm and the tree --------------- */
  const twmRandrBefore = numberFrom(twmModule, 'em_x11_randr_screen_changes');
  emX11.display.resize(1100, 800);
  await sleep(250);
  numberFrom(probe, 'probe_screen_pump');
  await sleep(150);

  const configureCount = numberFrom(probe, 'probe_screen_root_configure_count');
  const configureWidth = numberFrom(probe, 'probe_screen_root_configure_width');
  const configureHeight = numberFrom(probe, 'probe_screen_root_configure_height');
  record(
    'root ConfigureNotify reaches the client with the new size',
    configureCount >= 1 && configureWidth === 1100 && configureHeight === 800,
    `count=${configureCount} size=${configureWidth}x${configureHeight}`,
  );

  const randrEventCount = numberFrom(probe, 'probe_screen_randr_event_count');
  const probeRandrChanges = numberFrom(probe, 'probe_screen_randr_changes');
  record(
    'RRScreenChangeNotify reaches the client and is applied',
    randrEventCount >= 1 && probeRandrChanges >= 1,
    `events=${randrEventCount} applied=${probeRandrChanges}`,
  );

  const twmRandrAfter = await waitForValue(() => {
    const value = numberFrom(twmModule, 'em_x11_randr_screen_changes');
    return value > twmRandrBefore ? value : null;
  }, 3000);
  record(
    'RRScreenChangeNotify reaches twm',
    twmRandrAfter !== null,
    `twm changes ${twmRandrBefore}->${twmRandrAfter ?? numberFrom(twmModule, 'em_x11_randr_screen_changes')}`,
  );

  record(
    'the resized screen size is visible to the client Display',
    numberFrom(probe, 'probe_screen_screen_width') === 1100 &&
      numberFrom(probe, 'probe_screen_screen_height') === 800,
    `${numberFrom(probe, 'probe_screen_screen_width')}x${numberFrom(probe, 'probe_screen_screen_height')}`,
  );

  const chainLength = numberFrom(probe, 'probe_screen_walk_parent_chain');
  const chainIds: number[] = [];
  for (let index = 0; index < Math.max(0, chainLength); index += 1) {
    chainIds.push(
      Number(probe.ccall('probe_screen_chain_at', 'number', ['number'], [index])),
    );
  }
  record(
    'XQueryTree parent chain ends at the root',
    chainLength >= 3 &&
      chainIds[0] === probeWindow &&
      chainIds[chainLength - 1] === rootWindow &&
      chainIds.every((id) => id !== 0) &&
      (frameId === null || chainIds[1] === frameId),
    `length=${chainLength} chain=${chainIds.map((id) => `0x${id.toString(16)}`).join(' -> ')}`,
  );

  const translated = numberFrom(probe, 'probe_screen_translate');
  const translateX = numberFrom(probe, 'probe_screen_translate_x');
  const translateY = numberFrom(probe, 'probe_screen_translate_y');
  const localX = numberFrom(probe, 'probe_screen_local_x');
  const localY = numberFrom(probe, 'probe_screen_local_y');
  const frameOrigin = frameId === null ? null : host.getWindowAbsOrigin(frameId);
  record(
    'XTranslateCoordinates matches the twm frame origin plus the client offset',
    translated === 1 &&
      frameOrigin !== null &&
      Math.abs(translateX - (frameOrigin.ax + localX)) <= 1 &&
      Math.abs(translateY - (frameOrigin.ay + localY)) <= 1,
    `translate=${translateX},${translateY} frame=${frameOrigin?.ax ?? '?'},${frameOrigin?.ay ?? '?'} ` +
      `local=${localX},${localY}`,
  );

  /* ---- autoResize follows a later container change -------------------- */
  container.style.width = '980px';
  container.style.height = '720px';
  const containerApplied = await waitForValue(
    () =>
      emX11.display.width === 980 && emX11.display.height === 720
        ? true
        : null,
    2000,
  );
  record(
    'autoResize applies a later container change to canvas and X screen',
    containerApplied === true && canvas.width === 980 && canvas.height === 720,
    `screen=${emX11.display.width}x${emX11.display.height} ` +
      `canvas=${canvas.width}x${canvas.height} ` +
      `container=${container.clientWidth}x${container.clientHeight}`,
  );

  /* ---- twm drags a Tk toplevel --------------------------------------- */
  const tk = emX11.child_process.spawn(TK_URL, { thisProgram: 'tkprobe' });
  const tkModule = (await tk.module) as unknown as CcallSurface & {
    cwrap: (name: string, ret: string, args: string[], opts?: { async?: boolean }) => unknown;
  };
  await tk.ready;
  const evalAsync = tkModule.cwrap('tcldide_eval', 'number', ['string'], {
    async: true,
  }) as (code: string) => Promise<number>;
  const getVar = tkModule.cwrap('tcldide_get_var', 'string', ['string']) as (
    name: string,
  ) => string;

  const setupScript = [
    'proc __probe_heartbeat {} {',
    '  incr ::probe_hb',
    '  after 50 __probe_heartbeat',
    '}',
    'set ::probe_hb 0',
    'catch {destroy .probe_win}',
    'toplevel .probe_win',
    'wm title .probe_win "drag probe"',
    'wm geometry .probe_win 320x220+120+120',
    'label .probe_win.label -text "twm drag" -padx 24 -pady 24',
    'pack .probe_win.label',
    'update',
    'after 50 __probe_heartbeat',
    'after 400 {set ::probe_ready 1}',
    'vwait ::probe_ready',
    'set ::probe_geom [list [winfo id .probe_win] [winfo width .probe_win] \\',
    '  [winfo height .probe_win] [winfo rootx .probe_win] [winfo rooty .probe_win]]',
    'set ::probe_geom',
  ].join('\n');

  const geometryScript =
    'update idletasks; set ::probe_geom [list [winfo id .probe_win] ' +
    '[winfo width .probe_win] [winfo height .probe_win] ' +
    '[winfo rootx .probe_win] [winfo rooty .probe_win]]; set ::probe_geom';

  try {
    await withTimeout(evalAsync(setupScript), 15000, 'Tk toplevel setup');
    const before = parseGeometry(getVar('probe_geom'));
    if (!before) {
      record('Tk toplevel maps under twm', false, `geometry=${JSON.stringify(getVar('probe_geom'))}`);
    } else {
      const tkFrame = host.getWindowParent(before.id);
      record(
        'Tk toplevel maps under a twm frame',
        tkFrame !== 0 && tkFrame !== emX11.display.rootWindowId,
        `win=0x${before.id.toString(16)} frame=0x${tkFrame.toString(16)} geom=+${before.rootX}+${before.rootY}`,
      );

      const frameAttrs = host.getWindowAttrs(tkFrame);
      const framePosition = host.getWindowAbsOrigin(tkFrame);
      if (!frameAttrs || !framePosition) {
        record('twm frame geometry is visible to the host', false, 'frame missing from the host tree');
      } else {
        const startX = before.rootX + 60;
        const startY = before.rootY - 12;
        const endX = startX + 120;
        const endY = startY + 80;
        const heartbeatBefore = Number(getVar('probe_hb'));

        emX11.display.inject.mouseMove({ x: startX, y: startY, modifiers: 0 });
        emX11.display.inject.mouseDown({ x: startX, y: startY, button: 1, modifiers: 0 });
        for (let step = 1; step <= 6; step += 1) {
          emX11.display.inject.mouseMove({
            x: Math.round(startX + ((endX - startX) * step) / 6),
            y: Math.round(startY + ((endY - startY) * step) / 6),
            modifiers: BUTTON1_MASK,
          });
        }
        emX11.display.inject.mouseUp({
          x: endX,
          y: endY,
          button: 1,
          modifiers: BUTTON1_MASK,
        });

        await sleep(400);
        await withTimeout(evalAsync(geometryScript), 10000, 'Tk geometry refresh');
        const after = parseGeometry(getVar('probe_geom'));
        const heartbeatAfter = Number(getVar('probe_hb'));

        record(
          'the heartbeat keeps counting while twm drags the Tk frame',
          Number.isFinite(heartbeatAfter) && heartbeatAfter > heartbeatBefore,
          `heartbeat ${heartbeatBefore}->${heartbeatAfter}`,
        );

        if (!after) {
          record('twm moves the Tk frame by the drag delta', false, 'geometry unreadable after the drag');
        } else {
          record(
            'twm moves the Tk frame by the drag delta',
            Math.abs(after.rootX - before.rootX - 120) <= 2 &&
              Math.abs(after.rootY - before.rootY - 80) <= 2,
            `before=+${before.rootX}+${before.rootY} after=+${after.rootX}+${after.rootY}`,
          );

          const tkOrigin = host.getWindowAbsOrigin(after.id);
          record(
            'winfo rootx/rooty matches the frame position after the drag',
            tkOrigin !== null &&
              Math.abs(after.rootX - tkOrigin.ax) <= 2 &&
              Math.abs(after.rootY - tkOrigin.ay) <= 2,
            `winfo=+${after.rootX}+${after.rootY} host=${tkOrigin?.ax ?? '?'},${tkOrigin?.ay ?? '?'}`,
          );
        }
      }
    }
  } catch (error) {
    record('twm drags the Tk frame', false, String(error));
  }

  /* ---- a second instance keeps its own container and size ------------- */
  const emX11B = await createEmX11({
    canvas: canvasB,
    container: containerB,
    width: canvasB.width,
    height: canvasB.height,
    autoResize: true,
    loaderCache: 'bypass',
  });
  const secondWidth = containerB.clientWidth;
  const secondHeight = containerB.clientHeight;
  record(
    'a second instance takes its own container size',
    emX11B.display.width === secondWidth &&
      emX11B.display.height === secondHeight &&
      canvasB.width === secondWidth &&
      emX11.display.width === 980 &&
      emX11.display.height === 720,
    `first=${emX11.display.width}x${emX11.display.height} ` +
      `second=${emX11B.display.width}x${emX11B.display.height} ` +
      `container=${secondWidth}x${secondHeight}`,
  );

  const probeB = await probeFactory({
    ...emX11B.moduleOverrides,
    thisProgram: 'screen-probe-b',
    locateFile: (path: string) => `${PROBE_DIR}/${path}`,
  });
  numberFrom(probeB, 'probe_screen_setup');
  record(
    'the second instance client sees the second instance size',
    numberFrom(probeB, 'probe_screen_screen_width') === secondWidth &&
      numberFrom(probeB, 'probe_screen_screen_height') === secondHeight,
    `client=${numberFrom(probeB, 'probe_screen_screen_width')}x` +
      `${numberFrom(probeB, 'probe_screen_screen_height')} ` +
      `second=${emX11B.display.width}x${emX11B.display.height}`,
  );

  containerB.style.width = '700px';
  containerB.style.height = '520px';
  const secondApplied = await waitForValue(
    () =>
      emX11B.display.width === 700 && emX11B.display.height === 520
        ? true
        : null,
    2000,
  );
  record(
    'resizing one container leaves the other instance alone',
    secondApplied === true &&
      numberFrom(probeB, 'probe_screen_screen_width') === 700 &&
      numberFrom(probeB, 'probe_screen_screen_height') === 520 &&
      emX11.display.width === 980 &&
      emX11.display.height === 720,
    `first=${emX11.display.width}x${emX11.display.height} ` +
      `second=${emX11B.display.width}x${emX11B.display.height} ` +
      `client=${numberFrom(probeB, 'probe_screen_screen_width')}x` +
      `${numberFrom(probeB, 'probe_screen_screen_height')}`,
  );

  emX11.display.resize(1000, 760);
  await sleep(50);
  record(
    'display.resize affects only its own instance',
    emX11.display.width === 1000 &&
      emX11.display.height === 760 &&
      emX11B.display.width === 700 &&
      emX11B.display.height === 520 &&
      canvasB.width === 700,
    `first=${emX11.display.width}x${emX11.display.height} ` +
      `second=${emX11B.display.width}x${emX11B.display.height} ` +
      `second canvas=${canvasB.width}x${canvasB.height}`,
  );

  emX11B._host.dispose();
  containerB.style.width = '800px';
  containerB.style.height = '600px';
  container.style.width = '900px';
  container.style.height = '700px';
  const firstAfterDispose = await waitForValue(
    () =>
      emX11.display.width === 900 && emX11.display.height === 700
        ? true
        : null,
    2000,
  );
  record(
    'dispose removes only that instance observer',
    firstAfterDispose === true &&
      emX11B.display.width === 700 &&
      emX11B.display.height === 520,
    `first=${emX11.display.width}x${emX11.display.height} ` +
      `second=${emX11B.display.width}x${emX11B.display.height} ` +
      `second container=${containerB.clientWidth}x${containerB.clientHeight}`,
  );

  record(
    'no page-level size singleton remains',
    !Object.prototype.hasOwnProperty.call(globalThis, 'emX11ScreenSize'),
    `global=${String((globalThis as Record<string, unknown>)['emX11ScreenSize'])}`,
  );

  const failed = results.filter((item) => !item.ok).length;
  const ok = failed === 0 && results.length > 0;
  summary.textContent = ok
    ? `${results.length} checks passed`
    : `${failed} of ${results.length} failed`;
  summary.className = ok ? 'pass' : 'fail';

  await fetch('/__result', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({
      ok,
      results,
      lines,
      summary: `${results.length - failed}/${results.length} checks passed`,
    }),
  });
}

main().catch(async (error) => {
  const message = String(error && error.stack ? error.stack : error);
  log(`FAIL probe boot -- ${message}`);
  summary.textContent = 'probe boot failed';
  summary.className = 'fail';
  await fetch('/__result', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({
      ok: false,
      results: [{ name: 'probe boot', ok: false, detail: message }],
      lines,
      summary: '0/1 checks passed',
    }),
  });
});
