# MotifWasm

⚠️ This project is in early development and is not yet stable. Expect breaking changes and missing features.

OpenMotif (libXm) compiled to WebAssembly via [EmX11](https://github.com/DevScholar/em-x11), with the classic Periodic Table of Widgets demo. Based on [thentenaar/motif](https://github.com/thentenaar/motif).

![Periodic Screenshot](screenshots/periodic.png)

# Quick start

Run these from the repository root.

```bash
# Build libXm + periodic demo
pnpm --filter @devscholar/motif-wasm run build

# Dev server (default Vite port 5173)
pnpm --filter @devscholar/motif-wasm run dev
```

Open `http://localhost:5173/examples/periodic/`.

# Prerequisites

- **WSL** (Linux required — `emcmake`, `bash`, `gcc`)
- Emscripten SDK (`emsdk`), activated
- The parent em-x11 tree (or set `EM_X11_SRC`)

# License

LGPL-2.1-or-later