# Tcldide

A WebAssembly build of Tcl/Tk 8.6.15 that runs real Tk programs in the browser.

![tk-hello demo screenshot](./screenshots/counter.png)

Forked from [Wacl](https://github.com/ecky-l/wacl) by ecky-l — a WebAssembly build of Tcl (no GUI). Tk GUI support and the [em-x11](https://github.com/DevScholar/em-x11) X11 stack (display, input, compositing) were added by this fork.

# Two modes

Tcldide supports two runtime modes:

- **Tcl-only** (`loadTcldide()`) — pure Tcl scripting, no GUI. Lightweight wasm (libtcl8.6.a only).
- **Tk mode** (`loadTcldide({ tk: true })`) — full Tcl/Tk + em-x11 canvas. Dynamically imports em-x11 JS host.

# Prerequisites

- Linux
- Emscripten (latest emsdk recommended; `emcc` must be on `PATH`)
- Node.js ≥ 20, pnpm ≥ 9
- make, autoconf, wget
- The [em-x11](https://github.com/DevScholar/em-x11) tree this directory lives in, built first (`pnpm install && pnpm build:native` from the repository root)

# Quick start

Run these from the repository root.

```bash
pnpm --filter @devscholar/tcldide-demos run setup        # downloads Tcl/Tk sources, builds static archives
pnpm --filter @devscholar/tcldide-demos run build:native # compiles tcldide-runtime-base.wasm + tcldide-runtime-tk.wasm
pnpm --filter @devscholar/tcldide-demos run dev          # starts Vite dev server
```

`setup` checks that the parent em-x11 tree is built and prints instructions when it is not.

# Build

```bash
pnpm --filter @devscholar/tcldide-demos run build:native
```

# Run

```bash
pnpm --filter @devscholar/tcldide-demos run dev
```

# Known Issues

These are known issues that remain unresolved despite repeated attempts.

- In EmX11, running both TWM and Tcldide simultaneously causes the web page to freeze.

# Documentation

[docs/api.md](docs/api.md)

# License

BSD 3-Clause. See [LICENSE.md](LICENSE.md).
