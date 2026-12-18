# EmX11

⚠️ This project is in early development and is not yet stable. Expect breaking changes and missing features.

A WebAssembly implementation of the X11/Xlib C API that renders X windows to a browser Canvas, no real X server required. This project doesn't process X Protocol packets.

![TWM Screenshot](screenshots/twm-session.png)


# Prerequisites

- Linux (or WSL)
- Emscripten (latest emsdk recommended; `emcc` must be on `PATH`)
- Node.js ≥ 20, pnpm ≥ 9
- cmake ≥ 3.20, make, git

```bash
pnpm install
```

# Build (library only)

```bash
pnpm build
```

# Build with examples

```bash
pnpm build:examples
```

# Run

```bash
pnpm dev
```

# Apps

The applications built on top of this library live under `apps/` and share one clone, one install, and one lockfile.

- `apps/tcldide` runs Tcl/Tk programs.
- `apps/pyodide-tk` runs Python tkinter through Pyodide side modules.
- `apps/motif-wasm` runs OpenMotif applications.

```bash
pnpm setup:apps    # build the library, then fetch and build each app's external sources
pnpm build:apps    # build the library, then every app
```

Each app still owns its Vite config and dev server, so run `pnpm --filter <package> run dev` from the repo root. The app's package name is the `name` field in its `package.json`.

# Documentation

The JS API surface is documented in [docs/api.md](docs/api.md).

# License

MIT. Third-party X.Org code under `ignored-area/third-party/` and `native/include/` retains its original MIT / X Consortium license.
