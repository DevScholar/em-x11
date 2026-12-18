# Tests

This directory holds regression tests that run against a built artifact
rather than a source module.

## Static site dialog acceptance

`static-dialog-acceptance.mjs` runs the pyodide-tk dialog acceptance against
the packaged static site instead of the Vite dev server. It serves
`apps/pyodide-tk/dist` over HTTP with `Cross-Origin-Opener-Policy: same-origin`
and `Cross-Origin-Embedder-Policy: require-corp`, opens
`tests/dialog-acceptance.html` from the built site in headless Chrome through
Puppeteer, and waits for the in-page driver to publish
`globalThis.__dialogAcceptance`.

The driver is `apps/pyodide-tk/tests/dialog-acceptance.ts`, the same code the
dev server runner uses, so both runners check the same records. The page
opens `showinfo`, `askokcancel`, `askopenfilename`, `asksaveasfilename`,
`askdirectory` and `askcolor`, clicks the Tk buttons on the canvas, and
requires the heartbeat, the animation frame counter and the byte loss panel to
keep moving while each dialog is open. The run fails when a check fails, when
the driver throws, or when any request returns a 4xx or 5xx status. A missing
`examples/dialog-acceptance/demo.py` in the built site is a 404 and fails the
run, which is how the packaging gap stays closed.

### Build the site

The runner serves an existing build. Build the site once before the first run
and again after any change to the Python sources, the worker, the host code or
the page.

```
pnpm --filter @devscholar/pyodide-tk run build
```

That target builds the side modules, stages the runtime assets and runs the
vite build. On a machine where the native side is already built, refresh only
the web output with

```
pnpm --filter @devscholar/pyodide-tk run build:web
```

The site lands in `apps/pyodide-tk/dist`. The build needs `emcc` and a working
`apps/pyodide-tk` native build, see `docs/sandbox-build.md` for the sandbox
setup.

### Run the acceptance

```
pnpm test:dialog:static
```

That script is `node tests/static-dialog-acceptance.mjs`, so options go
through the node form.

```
node tests/static-dialog-acceptance.mjs --port 0 --timeout 600
```

The runner prints `PASS` and `FAIL` lines, a `summary: N/N checks passed`
line, the failed requests and the screenshot paths, then exits 0 when every
check passes. A run against the unpackaged page exits 2 and names the missing
file.

### Options

| Option | Default | Meaning |
| --- | --- | --- |
| `--site DIR` | `apps/pyodide-tk/dist` | built site directory to serve |
| `--port N` | `8120` | listen port, `0` asks the OS for a free port |
| `--timeout SECONDS` | `300` | bound on the page and on the driver |
| `--artifacts DIR` | `/tmp/em-x11-static-dialog` | screenshot directory |
| `--keep-open` | off | leave the server and the browser running for debugging |

`CHROME` overrides the browser binary. The lookup order is
`/opt/google/chrome/chrome`, `/usr/local/bin/google-chrome`,
`/usr/bin/google-chrome`, `/usr/bin/chromium` and `/usr/bin/chromium-browser`.

### Output

The runner writes one screenshot per driver stage to the artifact directory,
for example `dialog-open.png`, `showinfo-done.png` and `final.png`. The
screenshot directory is created when it does not exist and is not cleaned
between runs, so an old image can be mistaken for a new one when a stage is
skipped. Check the file time when a run looks wrong.

### Relationship to the dev server runner

`apps/pyodide-tk/tests/run-dialog-acceptance.mjs` keeps the dev server path
alive and stays the faster loop while editing.

```
pnpm --filter @devscholar/pyodide-tk run acceptance:dialog
```

The static runner covers what the dev server cannot, which is the packaged
page, the emitted `demo.py` files and the COOP and COEP headers a real host
adds. Run both when a change touches the dialog path or the packaging
scripts.

## GXxor pixel probe

`xor-overlay-probe.mjs` serves `dist` and opens `examples/xor-probe/` in
headless Chrome. The C probe draws a rectangle on the root window with a
`GXxor` GC and `IncludeInferiors`, erases it, then draws it again and exits
without erasing. The runner reads the canvas through `getImageData` and
checks that the outline is the channel-wise inverse of the pixels underneath,
that all four corners invert once, that a mapped child window is crossed,
that the second draw restores the canvas byte for byte, and that the exit
path drops the overlay.

```
pnpm build:examples
pnpm test:xor
```

The runner exits 0 only when every check passes. `--site DIR` and
`--timeout SECONDS` override the built site and the deadline.
