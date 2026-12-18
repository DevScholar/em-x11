# PyodideTk

⚠️ This project is in early development and is not yet stable. Expect breaking changes and missing features.

Run Tkinter with Python in the browser.

![tk-hello demo screenshot](./screenshots/tk-hello.png)

Built on top of [Pyodide](https://pyodide.org/); Tk's X11 calls are handled by the [em-x11](https://github.com/DevScholar/em-x11) tree this directory lives in. Optional Tcl→DOM bridge commands (`::tcldide::dom`, `::tcldide::jscall`) are built from `apps/tcldide`'s `opt/tcldide.c`.

# Prerequisites

- Linux
- Emscripten 5.0.3 (`emcc` must be on `PATH`)
- Node.js ≥ 20, pnpm ≥ 9
- GNU make, autoconf, and a host C compiler. The Makefile regenerates the Tcl and Tk configure scripts and runs `makestrs`, so `make`, `autoconf`, `m4`, `ar` and `ld` must resolve on `PATH`.
- The parent em-x11 tree (the Makefile auto-builds its native/ subset — no manual build needed)
- `apps/tcldide` present (**optional** — only needed for `::tcldide::*` Tcl→DOM commands)
- curl + tar — xbuildenv (wasm CPython headers) is auto-downloaded by `setup`

# Quick start

Run these from the repository root.

```bash
pnpm --filter @devscholar/pyodide-tk run setup   # downloads sources, builds .so side modules, stages assets
pnpm --filter @devscholar/pyodide-tk run dev     # starts Vite dev server
```

`setup` detects missing external dependencies, auto-downloads xbuildenv, and prints install instructions if anything is absent.

# Build

```bash
pnpm --filter @devscholar/pyodide-tk run build   # build:native → stage-assets → build:web (vite)
```

# Run

```bash
pnpm --filter @devscholar/pyodide-tk run dev
```

# Tests

`tests/run-dialog-acceptance.mjs` starts Vite, opens
`tests/dialog-acceptance.html` in headless Chrome through Puppeteer, clicks
the Tk buttons and the message box buttons on the canvas, and asserts that
the heartbeat and the animation frame counter keep advancing while the
dialog is open and that the return value reaches the main window. It exits
non-zero on a failed check.

```bash
pnpm --filter @devscholar/pyodide-tk run acceptance:dialog
```

`apps/pyodide-tk/examples/dialog-acceptance/` is the demo the driver runs.
`CHROME` overrides the browser binary and `ACCEPTANCE_ARTIFACTS` the
screenshot directory.

## IDLE

Pyodide removes `idlelib` from its standard library archive through
`PYZIP_EXCLUDE_FILES` in the xbuildenv `Makefile.envs`. Putting it back into
`python_stdlib.zip` is not enough. `idlelib.tree` looks for an `Icons`
directory next to its own `__file__` and raises `RuntimeError` when the module
comes from a zip, so the build ships idlelib as real files in `python.tar`
alongside `tkinter`.

```bash
make cpython-src
pnpm --filter @devscholar/pyodide-tk run stage-assets
pnpm --filter @devscholar/pyodide-tk run acceptance:idle
```

`examples/idle-acceptance/demo.py` runs `python -m idlelib`, reports whether a
Tk window appeared, and opens a tkinter message box on top of it for the
driver to click.

# Known Issues

These are known issues that remain unresolved despite repeated attempts.

- In EmX11, running both TWM and Tcldide simultaneously causes the web page to freeze.

- Message boxes work, but the file dialogs and the colour chooser still freeze: they call `tk_getOpenFile`, `tk_getSaveFile` and `tk_chooseColor`, which block inside Tcl the way `tk_messageBox` used to. See [dialog-issues.md](docs/dialog-issues.md) for the mechanism and the fix applied to message boxes.

# License

MIT (see [LICENSE.md](LICENSE.md)).
