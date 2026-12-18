# PyodideTk

⚠️ This project is in early development and is not yet stable. Expect breaking changes and missing features.

Run Tkinter with Python in the browser.

![tk-hello demo screenshot](./screenshots/tk-hello.png)

Built on top of [Pyodide](https://pyodide.org/); Tk's X11 calls are handled by the [em-x11](https://github.com/DevScholar/em-x11) tree this directory lives in. Optional Tcl→DOM bridge commands (`::tcldide::dom`, `::tcldide::jscall`) are built from `apps/tcldide`'s `opt/tcldide.c`.

# Prerequisites

- Linux
- Emscripten 5.0.3 (`emcc` must be on `PATH`)
- Node.js ≥ 20, pnpm ≥ 9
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

# Known Issues

These are known issues that remain unresolved despite repeated attempts.

- In EmX11, running both TWM and Tcldide simultaneously causes the web page to freeze.

- When attempting to open any dialog box in Common Dialogs, the web page freezes. (See [dialog-issues.md](docs/dialog-issues.md) for details.)

# License

MIT (see [LICENSE.md](LICENSE.md)).
