#!/usr/bin/env node
/*
 * Pixel-level GXxor probe.
 *
 * Serves the built demo site, opens examples/xor-probe in headless Chrome,
 * and reads the canvas directly. The C probe draws a rectangle on the root
 * with GXxor and IncludeInferiors, erases it, then draws it once more and
 * exits without erasing.
 *
 * Checks:
 *   - outline pixels are the channel-wise inverse of the pixels underneath
 *   - all four corners invert once instead of cancelling between edges
 *   - the top edge inverts a mapped child window, proving IncludeInferiors
 *   - redrawing the rectangle restores the canvas byte for byte
 *   - a process exit drops an overlay that was never erased
 *
 * Usage
 *   node tests/xor-overlay-probe.mjs [--site DIR] [--timeout SECONDS]
 *
 * The site has to be built first with pnpm build:examples.
 */

import { createReadStream, existsSync, statSync } from 'node:fs';
import { createServer } from 'node:http';
import { createRequire } from 'node:module';
import { dirname, extname, join, normalize, resolve, sep } from 'node:path';
import { fileURLToPath } from 'node:url';

const repoRoot = dirname(dirname(fileURLToPath(import.meta.url)));
const args = process.argv.slice(2);
const argValue = (name, fallback) => {
  const index = args.indexOf(name);
  return index >= 0 && args[index + 1] ? args[index + 1] : fallback;
};
const siteDir = resolve(repoRoot, argValue('--site', 'dist'));
const timeoutMs = Number(argValue('--timeout', '45')) * 1000;

const mimeByExt = {
  '.html': 'text/html; charset=utf-8',
  '.js': 'text/javascript; charset=utf-8',
  '.mjs': 'text/javascript; charset=utf-8',
  '.css': 'text/css; charset=utf-8',
  '.json': 'application/json; charset=utf-8',
  '.map': 'application/json; charset=utf-8',
  '.wasm': 'application/wasm',
  '.data': 'application/octet-stream',
  '.png': 'image/png',
  '.ico': 'image/x-icon',
};

function findChrome() {
  if (process.env.CHROME) return process.env.CHROME;
  const candidates = [
    '/opt/google/chrome/chrome',
    '/usr/local/bin/google-chrome',
    '/usr/bin/google-chrome',
    '/usr/bin/chromium',
    '/usr/bin/chromium-browser',
  ];
  return candidates.find((candidate) => existsSync(candidate));
}

function startServer() {
  const server = createServer((req, res) => {
    const requestUrl = new URL(req.url ?? '/', 'http://127.0.0.1');
    const decoded = decodeURIComponent(requestUrl.pathname);
    const relative = normalize(decoded).replace(/^([/\\])+/, '');
    let file = resolve(siteDir, relative);
    if (existsSync(file) && statSync(file).isDirectory()) {
      file = join(file, 'index.html');
    }
    if (
      (file !== siteDir && !file.startsWith(siteDir + sep))
      || !existsSync(file)
      || !statSync(file).isFile()
    ) {
      res.writeHead(404, { 'Content-Type': 'text/plain; charset=utf-8' });
      res.end(`not found: ${requestUrl.pathname}\n`);
      return;
    }
    res.writeHead(200, {
      'Content-Type': mimeByExt[extname(file).toLowerCase()] ?? 'application/octet-stream',
      'Content-Length': statSync(file).size,
      'Cache-Control': 'no-store',
      'Cross-Origin-Opener-Policy': 'same-origin',
      'Cross-Origin-Embedder-Policy': 'require-corp',
      'Cross-Origin-Resource-Policy': 'cross-origin',
    });
    createReadStream(file).pipe(res);
  });
  return new Promise((resolveListen, rejectListen) => {
    server.once('error', rejectListen);
    server.listen(0, '127.0.0.1', () => resolveListen(server));
  });
}

async function main() {
  const pagePath = join(siteDir, 'examples/xor-probe/index.html');
  if (!existsSync(pagePath)) {
    console.error(`xor probe: missing ${pagePath}`);
    console.error('build the demo site first with pnpm build:examples');
    return 2;
  }
  const chrome = findChrome();
  if (!chrome) {
    console.error('xor probe: chrome not found, set CHROME to the browser binary');
    return 2;
  }

  const requireFromRoot = createRequire(join(repoRoot, 'package.json'));
  const puppeteer = (await import(requireFromRoot.resolve('puppeteer'))).default;
  const server = await startServer();
  const baseUrl = `http://127.0.0.1:${server.address().port}`;
  const browser = await puppeteer.launch({
    executablePath: chrome,
    headless: 'new',
    args: ['--no-sandbox', '--disable-gpu', '--disable-dev-shm-usage'],
  });
  try {
    const page = await browser.newPage();
    await page.setViewport({ width: 1200, height: 900 });
    const failures = [];
    page.on('pageerror', (error) => failures.push(`pageerror: ${error.message}`));
    page.on('console', (message) => {
      if (
        message.type() === 'error'
        && !message.text().startsWith('Failed to load resource')
      ) {
        failures.push(`console: ${message.text()}`);
      }
    });
    console.log(`serving ${siteDir} on ${baseUrl}`);
    await page.goto(`${baseUrl}/examples/xor-probe/`, {
      waitUntil: 'domcontentloaded',
      timeout: timeoutMs,
    });
    const result = await page.evaluate(async (limitMs) => {
      const sleep = (ms) => new Promise((done) => setTimeout(done, ms));
      const deadline = Date.now() + limitMs;
      let canvas = null;
      while (Date.now() < deadline) {
        canvas = document.querySelector('canvas');
        if (canvas && canvas.width > 0 && canvas.height > 0) break;
        await sleep(50);
      }
      if (!canvas) return { error: 'canvas never appeared' };
      const ctx = canvas.getContext('2d');
      const width = canvas.width;
      const height = canvas.height;
      const grab = (x, y, w, h) => ctx.getImageData(x, y, w, h);
      const pixel = (data, x, y, dataWidth = width) => {
        const offset = (y * dataWidth + x) * 4;
        return [data[offset], data[offset + 1], data[offset + 2]];
      };
      const equal = (a, b) => a[0] === b[0] && a[1] === b[1] && a[2] === b[2];
      const inverse = (a) => [a[0] ^ 255, a[1] ^ 255, a[2] ^ 255];
      const waitFor = async (predicate) => {
        while (Date.now() < deadline) {
          if (predicate()) return true;
          await sleep(50);
        }
        return false;
      };

      const childPoint = { x: 160, y: 140 };
      let childReady = false;
      while (Date.now() < deadline) {
        const patch = grab(childPoint.x, childPoint.y, 1, 1);
        if (equal(pixel(patch.data, 0, 0, 1), [128, 128, 128])) {
          childReady = true;
          break;
        }
        await sleep(50);
      }
      if (!childReady) return { error: 'child window background never appeared' };

      const baselineImage = grab(0, 0, width, height);
      const baseline = baselineImage.data;
      const cornerPoints = [
        [120, 130],
        [220, 130],
        [220, 170],
        [120, 170],
      ];
      const edgePoints = [
        [125, 130],
        [220, 150],
        [170, 170],
        [120, 150],
      ];
      const childEdge = [160, 130];
      const inside = [170, 150];

      const visible = await waitFor(() => {
        const patch = grab(120, 130, 1, 1);
        return equal(pixel(patch.data, 0, 0, 1), [255, 255, 255]);
      });
      if (!visible) return { error: 'rectangle never appeared' };

      const duringImage = grab(0, 0, width, height);
      const during = duringImage.data;
      const corners = cornerPoints.map(([x, y]) => ({
        x,
        y,
        before: pixel(baseline, x, y),
        during: pixel(during, x, y),
        expected: inverse(pixel(baseline, x, y)),
      }));
      const edges = edgePoints.map(([x, y]) => ({
        x,
        y,
        before: pixel(baseline, x, y),
        during: pixel(during, x, y),
        expected: inverse(pixel(baseline, x, y)),
      }));
      const child = {
        x: childEdge[0],
        y: childEdge[1],
        before: pixel(baseline, childEdge[0], childEdge[1]),
        during: pixel(during, childEdge[0], childEdge[1]),
        expected: inverse(pixel(baseline, childEdge[0], childEdge[1])),
      };
      const interior = {
        x: inside[0],
        y: inside[1],
        before: pixel(baseline, inside[0], inside[1]),
        during: pixel(during, inside[0], inside[1]),
      };
      const cornersOk = corners.every((entry) => equal(entry.during, entry.expected));
      const edgesOk = edges.every((entry) => equal(entry.during, entry.expected));
      const childOk = equal(child.during, child.expected) && !equal(child.expected, child.before);
      const interiorOk = equal(interior.during, interior.before);

      const restored = await waitFor(() => {
        const now = grab(0, 0, width, height).data;
        if (now.length !== baseline.length) return false;
        for (let index = 0; index < now.length; index += 1) {
          if (now[index] !== baseline[index]) return false;
        }
        return true;
      });

      const childGone = await waitFor(() => {
        const patch = grab(childPoint.x, childPoint.y, 1, 1);
        return equal(pixel(patch.data, 0, 0, 1), [0, 0, 0]);
      });
      const overlayAgain = childGone && await waitFor(() => {
        const patch = grab(120, 130, 1, 1);
        return equal(pixel(patch.data, 0, 0, 1), [255, 255, 255]);
      });
      const overFormerChild = overlayAgain
        ? (() => {
            const patch = grab(childEdge[0], childEdge[1], 1, 1);
            return pixel(patch.data, 0, 0, 1);
          })()
        : null;

      const cleared = await waitFor(() => {
        const now = grab(0, 0, width, height).data;
        for (let index = 0; index < now.length; index += 4) {
          if (now[index] !== 0 || now[index + 1] !== 0 || now[index + 2] !== 0) return false;
        }
        return true;
      });

      return {
        size: { width, height },
        childReady,
        visible,
        corners,
        edges,
        child,
        interior,
        cornersOk,
        edgesOk,
        childOk,
        interiorOk,
        restored,
        childGone,
        overlayAgain,
        overFormerChild,
        cleared,
      };
    }, timeoutMs);

    const failuresAfter = [...failures];
    const checks = [
      ['rectangle becomes visible', result.visible === true],
      ['all four corners invert once', result.cornersOk === true],
      ['edge samples invert the pixels underneath', result.edgesOk === true],
      ['IncludeInferiors inverts the child window', result.childOk === true],
      ['rectangle interior stays untouched', result.interiorOk === true],
      ['second draw restores the canvas byte for byte', result.restored === true],
      ['child window is destroyed and repainted', result.childGone === true],
      ['second overlay is visible before exit', result.overlayAgain === true],
      ['second overlay covers the former child area', Array.isArray(result.overFormerChild)
        && result.overFormerChild[0] === 255
        && result.overFormerChild[1] === 255
        && result.overFormerChild[2] === 255],
      ['process exit clears the unerased overlay', result.cleared === true],
      ['no page errors', failuresAfter.length === 0],
    ];
    console.log(JSON.stringify(result, null, 2));
    let passed = 0;
    for (const [label, ok] of checks) {
      console.log(`${ok ? 'PASS' : 'FAIL'} ${label}`);
      if (ok) passed += 1;
    }
    for (const failure of failuresAfter) console.log(failure);
    console.log(`summary: ${passed}/${checks.length} checks passed`);
    return passed === checks.length ? 0 : 1;
  } finally {
    await browser.close();
    await new Promise((done) => server.close(done));
  }
}

process.exitCode = await main();
