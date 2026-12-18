#!/usr/bin/env node
/*
 * Static site dialog acceptance for apps/pyodide-tk.
 *
 * Serves the built static site over HTTP with the COOP and COEP headers
 * Pyodide needs, opens tests-dialog-acceptance.html in headless Chrome
 * through Puppeteer, and waits for the in-page driver to publish its
 * verdict. The driver is the same one the dev server runner uses, so the
 * checks are identical and only the delivery path differs.
 *
 * Usage
 *   node tests/static-dialog-acceptance.mjs [options]
 *
 *   --site DIR         built site directory, default apps/pyodide-tk/dist
 *   --port N           listen port, default 8120, 0 asks the OS
 *   --timeout SECONDS  page timeout, default 300
 *   --artifacts DIR    screenshot directory, default /tmp/em-x11-static-dialog
 *   --keep-open        leave the server running after the run, for debugging
 *
 * Environment
 *   CHROME              browser binary, overrides the built-in lookup
 *
 * The site has to be built first, because the page and its Python source
 * are produced by the vite build. See tests/README.md for the commands.
 * The runner exits 0 only when every check passes and no request returned
 * a 4xx or 5xx status.
 */

import { createReadStream, existsSync, mkdirSync, statSync } from 'node:fs';
import { createServer } from 'node:http';
import { createRequire } from 'node:module';
import { dirname, extname, join, normalize, resolve, sep } from 'node:path';
import { fileURLToPath } from 'node:url';

const repoRoot = dirname(dirname(fileURLToPath(import.meta.url)));

const args = process.argv.slice(2);
function argValue(name, fallback) {
  const index = args.indexOf(name);
  return index >= 0 && args[index + 1] ? args[index + 1] : fallback;
}
function hasFlag(name) {
  return args.includes(name);
}

const siteDir = resolve(repoRoot, argValue('--site', 'apps/pyodide-tk/dist'));
const port = Number(argValue('--port', '8120'));
const timeoutMs = Number(argValue('--timeout', '300')) * 1000;
const artifactDir = resolve(argValue('--artifacts', '/tmp/em-x11-static-dialog'));
const keepOpen = hasFlag('--keep-open');

const mimeByExt = {
  '.html': 'text/html; charset=utf-8',
  '.js': 'text/javascript; charset=utf-8',
  '.mjs': 'text/javascript; charset=utf-8',
  '.css': 'text/css; charset=utf-8',
  '.json': 'application/json; charset=utf-8',
  '.map': 'application/json; charset=utf-8',
  '.wasm': 'application/wasm',
  '.so': 'application/wasm',
  '.tar': 'application/x-tar',
  '.zip': 'application/zip',
  '.py': 'text/plain; charset=utf-8',
  '.txt': 'text/plain; charset=utf-8',
  '.svg': 'image/svg+xml',
  '.png': 'image/png',
  '.ico': 'image/x-icon',
  '.woff2': 'font/woff2',
  '.data': 'application/octet-stream',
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

function notFound(res, pathname) {
  res.writeHead(404, { 'Content-Type': 'text/plain; charset=utf-8' });
  res.end(`not found: ${pathname}\n`);
}

/* Resolve a request path inside the site directory. A path that escapes the
 * directory or names a directory without an index file is rejected. */
function resolveRequestPath(pathname) {
  let decoded;
  try {
    decoded = decodeURIComponent(pathname);
  } catch {
    return null;
  }
  const relative = normalize(decoded).replace(/^([/\\])+/, '');
  const absolute = resolve(siteDir, relative);
  if (absolute !== siteDir && !absolute.startsWith(siteDir + sep)) return null;
  if (existsSync(absolute) && statSync(absolute).isDirectory()) {
    const index = join(absolute, 'index.html');
    return existsSync(index) ? index : null;
  }
  return absolute;
}

function startServer() {
  const server = createServer((req, res) => {
    if (req.method !== 'GET' && req.method !== 'HEAD') {
      res.writeHead(405, { Allow: 'GET, HEAD' });
      res.end();
      return;
    }
    const requestUrl = new URL(req.url ?? '/', 'http://127.0.0.1');
    const file = resolveRequestPath(requestUrl.pathname);
    if (!file || !existsSync(file) || !statSync(file).isFile()) {
      notFound(res, requestUrl.pathname);
      return;
    }
    const stat = statSync(file);
    res.writeHead(200, {
      'Content-Type': mimeByExt[extname(file).toLowerCase()] ?? 'application/octet-stream',
      'Content-Length': stat.size,
      'Cache-Control': 'no-store',
      // Pyodide wants a cross origin isolated page for the shared memory path.
      'Cross-Origin-Opener-Policy': 'same-origin',
      'Cross-Origin-Embedder-Policy': 'require-corp',
      'Cross-Origin-Resource-Policy': 'cross-origin',
    });
    if (req.method === 'HEAD') {
      res.end();
      return;
    }
    createReadStream(file).pipe(res);
  });
  return new Promise((resolveListen, rejectListen) => {
    server.once('error', rejectListen);
    server.listen(port, '127.0.0.1', () => resolveListen(server));
  });
}

async function main() {
  const pagePath = join(siteDir, 'tests/dialog-acceptance.html');
  if (!existsSync(pagePath)) {
    console.error(`static dialog acceptance: missing ${pagePath}`);
    console.error('build the site first, see tests/README.md');
    return 2;
  }

  const requireFromApp = createRequire(join(repoRoot, 'apps/pyodide-tk/package.json'));
  const puppeteer = (await import(requireFromApp.resolve('puppeteer'))).default;
  mkdirSync(artifactDir, { recursive: true });

  const server = await startServer();
  const address = server.address();
  const baseUrl = `http://127.0.0.1:${address.port}`;
  console.log(`static site ${siteDir}`);
  console.log(`serving on ${baseUrl}`);

  let browser;
  let exitCode = 1;
  try {
    browser = await puppeteer.launch({
      executablePath: findChrome(),
      headless: true,
      args: [
        '--no-sandbox',
        '--disable-gpu',
        '--disable-dev-shm-usage',
        '--hide-scrollbars',
      ],
      defaultViewport: { width: 1280, height: 1100 },
    });

    const page = await browser.newPage();
    const pageLines = [];
    const failedRequests = [];
    page.on('console', (message) => pageLines.push(`[console] ${message.text()}`));
    page.on('pageerror', (error) => pageLines.push(`[pageerror] ${String(error)}`));
    page.on('response', (response) => {
      const status = response.status();
      if (status >= 400) failedRequests.push(`${status} ${response.url()}`);
    });

    await page.goto(`${baseUrl}/tests/dialog-acceptance.html`, {
      waitUntil: 'domcontentloaded',
      timeout: timeoutMs,
    });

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
    if (failedRequests.length) {
      console.log('-- failed requests --');
      for (const line of failedRequests) console.log(line);
    }
    for (const shot of screenshots) console.log(`screenshot: ${shot}`);
    if (pageLines.length) {
      console.log('-- page console --');
      for (const line of pageLines) console.log(line);
    }

    const checksPassed =
      result.ok === true &&
      result.results.length > 0 &&
      result.results.every((item) => item.ok);
    const requestsClean = failedRequests.length === 0;
    exitCode = checksPassed && requestsClean ? 0 : 1;
    console.log(
      `static dialog acceptance: ${checksPassed ? 'checks pass' : 'checks fail'}, ` +
        `${requestsClean ? 'no failed request' : `${failedRequests.length} failed request`}`,
    );
  } finally {
    if (keepOpen) {
      console.log(`server left open on ${baseUrl}, stop it with Ctrl-C`);
    } else {
      if (browser) await browser.close().catch(() => {});
      await new Promise((done) => server.close(done));
    }
  }
  return exitCode;
}

main()
  .then((code) => {
    if (!keepOpen) process.exit(code);
  })
  .catch((error) => {
    console.error(`static dialog acceptance failed: ${String(error?.stack ?? error)}`);
    process.exit(1);
  });
