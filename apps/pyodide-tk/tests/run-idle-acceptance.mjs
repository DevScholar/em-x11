#!/usr/bin/env node
/*
 * Headless runner for the pyodide-tk IDLE acceptance.
 *
 * Starts the Vite server for apps/pyodide-tk, opens tests/idle-acceptance.html
 * in headless Chrome through Puppeteer, waits for the in-page driver, prints
 * its lines, saves a screenshot per stage, and exits non-zero on a failed
 * check.
 *
 * Usage: node tests/run-idle-acceptance.mjs [--port 8131] [--timeout 240]
 * CHROME=/path/to/chrome overrides the browser binary. Screenshots land in
 * $ACCEPTANCE_ARTIFACTS (default /tmp/pyodide-tk-idle).
 */

import { existsSync, mkdirSync } from 'node:fs';
import { createRequire } from 'node:module';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const appDir = dirname(here);
const requireFromApp = createRequire(join(appDir, 'package.json'));

const args = process.argv.slice(2);
function argValue(name, fallback) {
  const index = args.indexOf(name);
  return index >= 0 && args[index + 1] ? args[index + 1] : fallback;
}

const port = Number(argValue('--port', '8131'));
const timeoutMs = Number(argValue('--timeout', '240')) * 1000;
const mode = argValue('--mode', '');
const artifactDir = process.env.ACCEPTANCE_ARTIFACTS || '/tmp/pyodide-tk-idle';
mkdirSync(artifactDir, { recursive: true });

function findChrome() {
  if (process.env.CHROME) return process.env.CHROME;
  const candidates = [
    '/opt/google/chrome/chrome',
    '/usr/local/bin/google-chrome',
    '/usr/bin/chromium',
  ];
  return candidates.find((candidate) => existsSync(candidate));
}

let server;
let browser;
let exitCode = 1;
try {
  const viteModule = await import(requireFromApp.resolve('vite'));
  const createServer = viteModule.createServer ?? viteModule.default.createServer;
  server = await createServer({
    root: appDir,
    configFile: join(appDir, 'vite.config.ts'),
    server: { host: '127.0.0.1', port, strictPort: true },
    logLevel: 'warn',
  });
  await server.listen();
  console.log(`dev server ready on http://127.0.0.1:${port}`);

  const puppeteer = (await import(requireFromApp.resolve('puppeteer'))).default;
  browser = await puppeteer.launch({
    executablePath: findChrome(),
    headless: true,
    args: [
      '--no-sandbox',
      '--disable-gpu',
      '--disable-dev-shm-usage',
      '--hide-scrollbars',
    ],
    defaultViewport: { width: 1280, height: 1200 },
  });

  const page = await browser.newPage();
  const consoleLines = [];
  page.on('console', (message) => consoleLines.push(`[console] ${message.text()}`));
  page.on('pageerror', (error) => consoleLines.push(`[pageerror] ${String(error)}`));

  await page.goto(
    `http://127.0.0.1:${port}/tests/idle-acceptance.html` +
      (mode ? `?mode=${encodeURIComponent(mode)}` : ''),
    { waitUntil: 'domcontentloaded' },
  );

  let lastStage = '';
  let dialogShot = false;
  let aboutShot = false;
  const screenshots = [];
  const shotTimer = setInterval(async () => {
    try {
      if (!dialogShot) {
        const open = await page.evaluate(() => globalThis.__idleDialog === true);
        if (open) {
          dialogShot = true;
          const file = join(artifactDir, 'idle-dialog.png');
          await page.screenshot({ path: file });
          screenshots.push(file);
        }
      }
      if (!aboutShot) {
        const open = await page.evaluate(() => globalThis.__idleAbout === true);
        if (open) {
          aboutShot = true;
          const file = join(artifactDir, 'idle-about.png');
          await page.screenshot({ path: file });
          screenshots.push(file);
        }
      }
      const stage = await page.evaluate(() => globalThis.__idleStage ?? '');
      if (stage && stage !== lastStage) {
        lastStage = stage;
        const file = join(artifactDir, `idle-${stage}.png`);
        await page.screenshot({ path: file });
        screenshots.push(file);
      }
    } catch {
      /* page busy or closing */
    }
  }, 400);

  let result;
  try {
    await page.waitForFunction(
      () => globalThis.__idleAcceptance && globalThis.__idleAcceptance.done === true,
      { timeout: timeoutMs, polling: 250 },
    );
  } catch {
    await page.evaluate(() => globalThis.__idleFinish?.());
  } finally {
    clearInterval(shotTimer);
    result = await page.evaluate(() => globalThis.__idleAcceptance);
    const debug = await page.evaluate(() => globalThis.__idleDebug);
    if (debug) console.log(`debug state: ${JSON.stringify(debug)}`);
    const finalShot = join(artifactDir, 'idle-final.png');
    await page.screenshot({ path: finalShot }).catch(() => {});
    if (!screenshots.includes(finalShot)) screenshots.push(finalShot);
  }

  if (!result) throw new Error('the page produced no result');
  for (const line of result.lines) console.log(line);
  console.log(`summary: ${result.summary}`);
  for (const shot of screenshots) console.log(`screenshot: ${shot}`);
  if (consoleLines.length) {
    console.log('-- page console --');
    for (const line of consoleLines) console.log(line);
  }
  exitCode = result.ok ? 0 : 1;
} catch (error) {
  console.error(`idle acceptance failed: ${String(error && error.stack ? error.stack : error)}`);
  exitCode = 1;
} finally {
  if (browser) await browser.close().catch(() => {});
  if (server) await server.close().catch(() => {});
}

process.exit(exitCode);
