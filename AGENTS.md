# AGENTS.md — instructions for AI agents working on em-x11

## Environment

- All commands run inside WSL via `wsl bash -ic`. Do not use Windows-native tools.
- Paths use WSL conventions (`/mnt/c/...`), not Windows backslash paths.
- **Never run `pnpm dev`.** The dev server must be run from Linux (not Windows) because WSL→Win FS HMR is broken. Instead, give the user the exact `cd` + `pnpm dev` command to copy-paste and run themselves — without any `wsl` prefix, since the user executes commands directly in a Linux terminal. Do not attempt to start the dev server in any form (background, foreground, or otherwise) — always delegate it to the user.

## Prerequisites (host tools)

The build script requires one host tool. It is **not** auto-installed, the user must install it manually:

| Tool | Why | Debian/Ubuntu | Fedora | macOS |
|------|-----|---------------|--------|-------|
| `cc` / `gcc` / `clang` | Compile `makestrs` from libXt source to generate `StringDefs.c/.h`, `Shell.h` | `sudo apt install gcc` | `sudo dnf install gcc` | `xcode-select --install` |

`fetch-third-party.sh` checks for the host C compiler at startup and prints a clear error message with install instructions if it is missing. It never attempts to install anything automatically.

`bison` and `flex` are not required. The only package with a grammar is twm, and its release tarball already ships the bison output `src/gram.c` and `src/gram.h` plus the flex output `src/lex.c`, so `examples/twm/CMakeLists.txt` compiles those files and nothing regenerates them from `src/gram.y` or `src/lex.l`. twm's own `configure` probes for yacc anyway, because it tests for `gram.c` at the package root and the file lives in `src/`, so `fetch-third-party.sh` passes `YACC=true` for twm to stop the probe from aborting the run. The fetch step also checks that the three files exist before configure runs and stops with an explicit message if a future tarball drops them.

## One-step setup

After cloning and installing the prerequisites above, a single command prepares everything:

```
pnpm install
```

`postinstall` runs `bash scripts/fetch-third-party.sh`, which downloads and extracts all third-party X.Org sources and runs `makestrs` to generate files the upstream tarball doesn't ship. No separate fetch step needed.

## Directory layout

```
em-x11/
├── AGENTS.md                  — this file
├── CMakeLists.txt             — root build: native/ + third-party/ + examples/
├── package.json               — scripts: postinstall, build, build:examples, dev
├── patches/                   — patches applied on top of upstream third-party sources
│   ├── gl4es/                 —   one subdirectory per patched program
│   └── rl_json/
├── scripts/
│   ├── fetch-third-party.sh   — populates ignored-area/third-party/ from tarballs
│   ├── check-clang-format.sh  — formatting gate run by postinstall
│   ├── strip-git.sh           — removes nested .git directories after a fetch
│   ├── em-x11-pkg-config      — pkg-config shim for the em-x11 port
│   └── em-x11-config.cache    — autotools cache for cross-compilation configure
├── ignored-area/              — gitignored; created by fetch-third-party.sh
│   ├── tarballs/              —   cached upstream tarballs, used by the fetch scripts
│   ├── temp/                  —   temporary staging during fetch (cleaned per-package)
│   └── third-party/           —   extracted upstream X.Org sources (libXt, xeyes, …)
├── native/                    — em-x11's own Xlib implementation (C)
│   ├── CMakeLists.txt         —   archives, side modules, the fork component
│   ├── include/               —   public X11 headers
│   ├── em_x11/                —   bridges, display, wait core, fork kernel
│   ├── dix/                   —   device-independent X layer
│   ├── libX11/                —   Xlib client API
│   └── Xext/, render/, xkb/, glx/ — extension stubs
├── examples/                  — demo applications
│   ├── hello/                 —   minimal Xlib window
│   ├── xt-hello/              —   Xt Shell + widget
│   ├── xeyes/, xcalc/         —   classic X apps
│   ├── glx-gl4es/             —   GLX triangle through gl4es
│   ├── glxgears-gl4es/        —   mesa-demos glxgears through gl4es
│   ├── fork-hello/            —   fork and waitpid through the fork pass
│   ├── twm/                   —   window manager artifact, spawned by twm-session
│   └── twm-session/           —   combined twm + xeyes + xcalc, the only page that
│                                  ships its own index.html
├── apps/                      — downstream applications (plain directories, not submodules)
│   ├── tcldide/               —   Tcl/Tk 8.6 runtime, Tk mode links this library
│   ├── pyodide-tk/            —   Python tkinter through Pyodide side modules
│   └── motif-wasm/            —   OpenMotif libXm and its demos
├── src/                       — TypeScript host/runtime (browser side)
│   ├── api/                   —   public JS API
│   ├── host/                  —   window tree, compositor, input routing, …
│   └── runtime/               —   per-app launchers, MEMFS staging
├── cmake/
│   ├── em_x11_demo.cmake      —   shared CMake helper for all examples
│   ├── em_x11_fork_pass.cmake —   fork pass plugin and the bitcode pipeline
│   ├── em_x11-config.cmake    —   installed package config, exports em_x11::fork
│   └── third-party/           —   CMakeLists.txt for each third-party library, copied
│                                  into ignored-area/third-party/ during fetch
├── tools/
│   ├── fork-pass/             —   the LLVM pass that coroutinises fork and wait
│   └── ports/                 —   emscripten port script (em_x11.py)
├── docs/                      — build, API and subsystem notes
├── references/                — gitignored; strictly for reference only; must NOT be used by
│                                 any build script or fetch-third-party.sh
└── build/                     — gitignored; cmake build output, artifacts land in build/artifacts/
```

Key distinction: `cmake/third-party/` holds CMakeLists.txt for third-party libraries (committed). Pre-generated files that upstream would normally produce via build tools are generated during `fetch-third-party.sh` — StringDefs.c/StringDefs.h/Shell.h are produced by compiling and running `util/makestrs` from the libXt tarball with the host C compiler. config.h is generated by running `emconfigure ./configure` against each package during the fetch, using `scripts/em-x11-config.cache` to pre-seed all autotools probes. `ignored-area/third-party/` holds the actual upstream source (gitignored).

## Build

```
pnpm build               # library only (cmake -DBUILD_EXAMPLES=OFF + host IIFE)
pnpm build:examples      # library + all demos + demo site (cmake -DBUILD_EXAMPLES=ON + vite build)
```

## Apps (downstream projects)

`apps/<name>/` holds a complete application that consumes this library. Those directories are plain files in this repository, not git submodules and not git subtree merges, so editing and building them needs no extra git commands. They are pnpm workspace packages and share the root `pnpm-lock.yaml`.

- From an app directory the library root is `../..`. `EM_X11_SRC` (motif-wasm) and `EM_X11_DIR` (tcldide, pyodide-tk) override that path, but the default must stay `../..`.
- Do not add a nested `.git` directory or a per-app `pnpm-lock.yaml`. Both break the single-clone workflow.
- App `postinstall` hooks are `setup` scripts instead, so `pnpm install` never needs `emcc`. Run `pnpm setup:apps` to prepare external sources and `pnpm build:apps` to build everything.

## Adding a new third-party dependency

- Add an entry to the `LIBS` array in `scripts/fetch-third-party.sh`.
- If it is a library, create `cmake/third-party/<name>/CMakeLists.txt`.
- If it needs pre-generated files (files the upstream build tools would produce, like makestrs output), add generation logic to `fetch-third-party.sh` so they are produced during `pnpm install`. Do NOT check pre-generated files into git.
- If it needs patching, put `.patch` files under `patches/<name>/`.
- Add `add_subdirectory(ignored-area/third-party/<name>)` to root `CMakeLists.txt`.

## Common pitfalls

- **`.gitignore` uses anchored patterns.** `/third-party/` at root is now under `ignored-area/third-party/`; the entire `ignored-area/` tree is gitignored.
- **CMake target names.** The core X11 static library target is `X11` (not `em_x11_static` — that was renamed). The CMakeLists.txt files under `cmake/third-party/` reference `X11` in their `target_link_libraries`.
- **Demo CMakeLists reference paths.** The demo/examples CMakeLists files use `${CMAKE_SOURCE_DIR}/ignored-area/third-party/<name>` for source paths.
- **Build must be done inside WSL.** cmake/emcc toolchain is only available there. Do not try to build from Windows.
- **Do not modify files under `ignored-area/`.** They are regenerated by `fetch-third-party.sh`. Upstream changes go in `patches/`, the config cache at `scripts/em-x11-config.cache`, or by adding files to `native/`. Modifying third-party code is not allowed — any such modifications will be permanently discarded. You can only achieve your goals by modifying the source code of em-x11 itself. Nevertheless, overriding Emscripten's built-in functions (like `execvp`) is permitted when truly necessary, but should be a last resort.
- **`references/` is strictly for reference only.** No build script, fetcher, CMakeLists, or test helper may depend on or read from `references/`. Pre-generated files must be produced by `fetch-third-party.sh` during `pnpm install`, not checked into git.
