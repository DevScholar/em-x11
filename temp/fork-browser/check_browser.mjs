// Opens the fork-hello demo in headless Chrome and checks that the fork
// result reaches the canvas. The demo draws its two exit codes with
// XDrawString, the host turns that into ctx.fillText, so hooking fillText
// captures the exact string the window shows. Node 22 ships a global
// WebSocket, which is all the Chrome DevTools Protocol client needs here.

import { spawn } from 'node:child_process';
import { mkdirSync, writeFileSync } from 'node:fs';
import { setTimeout as delay } from 'node:timers/promises';

const chromeBinary = process.env.CHROME_BINARY
  ?? `${process.env.HOME}/.cache/ms-playwright/chromium-1228/chrome-linux64/chrome`;
const pageUrl = process.env.DEMO_URL ?? 'http://127.0.0.1:5173/examples/fork-hello/';
const debugPort = 9333;
const outputDirectory = '/tmp/fork-browser';

const expectDrawn = ['parent exit 22', 'child exit 21', 'parent action', 'child action'];
const glueUrl = new URL('../../artifacts/fork-hello/fork-hello.js', pageUrl).href;

function startChrome() {
  return spawn(
    chromeBinary,
    [
      '--headless=new',
      '--no-sandbox',
      '--disable-gpu',
      '--hide-scrollbars',
      '--window-size=1024,768',
      `--remote-debugging-port=${debugPort}`,
      `--user-data-dir=${outputDirectory}/chrome-profile`,
      'about:blank',
    ],
    { stdio: 'ignore' },
  );
}

async function waitForDebugger() {
  for (let attempt = 0; attempt < 60; attempt += 1) {
    try {
      const response = await fetch(`http://127.0.0.1:${debugPort}/json/version`);
      if (response.ok) return;
    } catch {
      // Chrome is still starting.
    }
    await delay(250);
  }
  throw new Error('Chrome did not open its debugging port');
}

async function openPage() {
  const response = await fetch(`http://127.0.0.1:${debugPort}/json/new?about:blank`, {
    method: 'PUT',
  });
  if (!response.ok) throw new Error(`devtools new page failed with ${response.status}`);
  const target = await response.json();
  const socket = new WebSocket(target.webSocketDebuggerUrl);
  await new Promise((resolve, reject) => {
    socket.onopen = resolve;
    socket.onerror = () => reject(new Error('devtools socket failed'));
  });
  let nextId = 1;
  const pending = new Map();
  socket.onmessage = (event) => {
    const message = JSON.parse(event.data);
    if (message.id && pending.has(message.id)) {
      const { resolve, reject } = pending.get(message.id);
      pending.delete(message.id);
      if (message.error) reject(new Error(message.error.message));
      else resolve(message.result);
    }
  };
  const send = (method, params = {}) => {
    const id = nextId;
    nextId += 1;
    socket.send(JSON.stringify({ id, method, params }));
    return new Promise((resolve, reject) => pending.set(id, { resolve, reject }));
  };
  return { socket, send };
}

const captureTextHook = `(() => {
  const drawn = (globalThis.__forkHelloText = []);
  const prototypes = [
    globalThis.CanvasRenderingContext2D?.prototype,
    globalThis.OffscreenCanvasRenderingContext2D?.prototype,
  ].filter(Boolean);
  for (const prototype of prototypes) {
    for (const name of ['fillText', 'strokeText']) {
      const original = prototype[name];
      if (!original) continue;
      prototype[name] = function (text, ...rest) {
        drawn.push(String(text));
        return original.call(this, text, ...rest);
      };
    }
  }
  globalThis.addEventListener('error', (event) => drawn.push('error ' + event.message));
})();`;

async function main() {
  mkdirSync(outputDirectory, { recursive: true });
  const chrome = startChrome();
  let socket;
  try {
    await waitForDebugger();
    const page = await openPage();
    socket = page.socket;
    const { send } = page;
    await send('Page.enable');
    await send('Runtime.enable');
    await send('Page.addScriptToEvaluateOnNewDocument', { source: captureTextHook });
    socket.addEventListener('message', (event) => {
      const message = JSON.parse(event.data);
      if (message.method === 'Runtime.consoleAPICalled') {
        const text = (message.params.args ?? []).map((a) => a.value ?? a.description ?? '').join(' ');
        console.log(`console ${message.params.type}: ${text}`);
      }
      if (message.method === 'Runtime.exceptionThrown') {
        console.log(`exception ${message.params.exceptionDetails.text} ${message.params.exceptionDetails.exception?.description ?? ''}`);
      }
    });
    const glue = await (await fetch(glueUrl)).text();
    const usesSuspending = glue.includes('new WebAssembly.Suspending');
    const usesPromising = glue.includes('WebAssembly.promising');
    console.log(`glue suspending ${usesSuspending} promising ${usesPromising}`);

    await send('Page.navigate', { url: pageUrl });

    const readDrawn = async () => {
      const result = await send('Runtime.evaluate', {
        expression: 'JSON.stringify(globalThis.__forkHelloText ?? [])',
        returnByValue: true,
      });
      return JSON.parse(result.result.value ?? '[]');
    };
    const waitFor = async (needle, attempts = 60) => {
      let drawn = [];
      for (let attempt = 0; attempt < attempts; attempt += 1) {
        await delay(500);
        drawn = await readDrawn();
        if (drawn.some((text) => text.includes(needle))) return drawn;
      }
      return drawn;
    };
    const click = async (x, y) => {
      for (const type of ['mousePressed', 'mouseReleased']) {
        await send('Input.dispatchMouseEvent', {
          type,
          x,
          y,
          button: 'left',
          buttons: type === 'mousePressed' ? 1 : 0,
          clickCount: 1,
        });
        await delay(60);
      }
    };

    let drawn = await waitFor('click the button once per process');
    if (!drawn.some((text) => text.includes('click the button'))) {
      console.log('FAIL the demo window never appeared');
      process.exitCode = 1;
      return;
    }

    await click(200, 150);
    drawn = await waitFor('parent action');
    await click(340, 190);
    drawn = await waitFor('child action');
    drawn = await waitFor('parent exit', 80);

    const screenshot = await send('Page.captureScreenshot', { format: 'png' });
    writeFileSync(`${outputDirectory}/fork-hello.png`, Buffer.from(screenshot.data, 'base64'));

    const joined = drawn.join('\n');
    console.log(`drawn text\n${joined}`);
    const missing = expectDrawn.filter((text) => !joined.includes(text));
    if (missing.length > 0) {
      console.log(`FAIL the canvas never showed ${missing.join(' and ')}`);
      process.exitCode = 1;
      return;
    }
    if (!usesSuspending || !usesPromising) {
      console.log('FAIL the linked module carries no JSPI wrappers');
      process.exitCode = 1;
      return;
    }
    console.log('PASS both processes ran the button action inside their own kernel turn');
  } finally {
    socket?.close();
    chrome.kill('SIGKILL');
  }
}

await main();
