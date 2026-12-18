#!/usr/bin/env node
/*
 * Headless runner for the pyodide-tk dialog acceptance.
 *
 * Starts a Vite server for apps/pyodide-tk through its Node API, opens
 * tests/dialog-acceptance.html in headless Chrome through Puppeteer,
 * waits for the in-page driver to finish, prints its lines, and exits
 * non-zero on a failed check.
 *
 * Usage: node tests/run-dialog-acceptance.mjs [--port 8130] [--timeout 260]
 * CHROME=/path/to/chrome overrides the browser binary. Screenshots land
 * in $ACCEPTANCE_ARTIFACTS (default /tmp/pyodide-tk-acceptance).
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

const port = Number(argValue('--port', '8130'));
const timeoutMs = Number(argValue('--timeout', '260')) * 1000;
const artifactDir = process.env.ACCEPTANCE_ARTIFACTS || '/tmp/pyodide-tk-acceptance';
mkdirSync(artifactDir, { recursive: true });

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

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
    args: ['--no-sandbox', '--disable-gpu', '--disable-dev-shm-usage', '--hide-scrollbars'],
    defaultViewport: { width: 1280, height: 1100 },
  });

  const page = await browser.newPage();
  const consoleLines = [];
  page.on('console', (message) => consoleLines.push(`[console] ${message.text()}`));
  page.on('pageerror', (error) => consoleLines.push(`[pageerror] ${String(error)}`));

  const pageUrl = `http://127.0.0.1:${port}/tests/dialog-acceptance.html`;
  await page.goto(pageUrl, { waitUntil: 'domcontentloaded' });

  let lastStage = '';
  const screenshots = [];
  const shotTimer = setInterval(async () => {
    try {
      const stage = await page.evaluate(() => globalThis.__dialogStage ?? '');
      if (stage && stage !== lastStage) {
        lastStage = stage;
        const file = join(artifactDir, `${stage}.png`);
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
      () => globalThis.__dialogAcceptance && globalThis.__dialogAcceptance.done === true,
      { timeout: timeoutMs, polling: 250 },
    );
    result = await page.evaluate(() => globalThis.__dialogAcceptance);
  } finally {
    clearInterval(shotTimer);
    const finalShot = join(artifactDir, 'final.png');
    await page.screenshot({ path: finalShot }).catch(() => {});
    if (!screenshots.includes(finalShot)) screenshots.push(finalShot);
  }

  for (const line of result.lines) console.log(line);
  console.log(`summary: ${result.summary}`);
  for (const shot of screenshots) console.log(`screenshot: ${shot}`);
  if (consoleLines.length) {
    console.log('-- page console --');
    for (const line of consoleLines) console.log(line);
  }
  exitCode = result.ok ? 0 : 1;
} catch (error) {
  console.error(`dialog acceptance failed: ${String(error && error.stack ? error.stack : error)}`);
  exitCode = 1;
} finally {
  if (browser) await browser.close().catch(() => {});
  if (server) await server.close().catch(() => {});
}

process.exit(exitCode);
