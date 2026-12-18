# Building in a minimal Linux sandbox

The cloud sandbox has no compiler, no make, no autoconf and no bison, and
the account has no root. Everything below records which of those the repo
build actually needs, and how the sandbox satisfies them.

## Host tools the build asks for

- `emcc` for every wasm compile and link. Sourced from the Emscripten SDK
  with `source <emsdk>/emsdk_env.sh`.
- `cmake` and `ninja` for the em-x11 and tcldide native builds. Both
  install from PyPI into a virtualenv, which avoids the PEP 668
  restriction on the system Python.
- `make` for the Tcl, Tk and em-x11 third-party builds. Not present in the
  image and not installable without root, so it is bootstrapped from the
  GNU make 4.4.1 tarball with `build.sh` and the `cc` shim below.
- `wget` for the Tcl and Tk release tarballs. Present.
- `curl` for the X.Org third-party tarballs. Present.

## Removed: autoconf

`apps/tcldide/Makefile` used to run `autoconf` in `unix/` right after
unpacking Tcl and Tk, and `apps/tcldide/setup.sh` refused to start without
it. The release tarballs ship a generated `unix/configure`, which is what
the build runs, and this tree never edits `unix/configure.in`. Both calls
are gone, and so is the prerequisite check. `make tcldideprep` and
`make tkprep` now succeed on a machine without autoconf.

## Remaining: a host C compiler

Two places still compile for the host.

- `scripts/fetch-third-party.sh` builds libXt's `util/makestrs.c` and runs
  it to generate `StringDefs.c`, `StringDefs.h` and `Shell.h`. That tool
  runs on the host, not in wasm.
- Bootstrapping GNU make, as described above.

A `cc` shim forwards to the clang bundled in the `ziglang` wheel, and an
`ld` shim forwards to `zig ld.lld`. `ar`, `ranlib`, `nm`, `objcopy` and
`strip` come from the Emscripten SDK's LLVM toolchain. These are wrappers
around real compilers rather than substitutes, so the binaries they
produce behave normally.

The libXt step could be dropped by compiling `makestrs` with `emcc` and
running it under `node`, which would remove the host compiler from the
third-party fetch entirely. That change belongs with the fetch script,
which another task is editing for bison, so it is not done here.

## Remaining: bison

`scripts/fetch-third-party.sh` exits when `bison` is missing. Only packages
with a yacc grammar need it, and the library set em-x11 links against
(xtrans, xorgproto, libICE, libSM, libXt, libXmu, libXpm, libXaw,
xbitmaps) has none. The sandbox uses a stand-in that answers `--version`
and fails on any real invocation, after which the script's own fallback
generates `config.h` from `config.h.in`. `flex` has the same shape.

The `build/twm-no-bison` branch drops the requirement properly for twm, so
this note is expected to shrink once that lands.

## Shim files

All of them live in `temp/toolchain/`, which is ignored by git.

| File | Purpose |
| --- | --- |
| `cc` | `zig cc`, the host compiler |
| `ld` | `zig ld.lld`, the host linker |
| `ar`, `ranlib`, `nm`, `objcopy`, `strip` | Emscripten SDK `llvm-*` equivalents |
| `autoconf` | no longer needed by the build, kept only for older checkouts |
| `bison` | answers `--version`, fails otherwise |

`ZIG` and the make prefix can be overridden through the environment. The
make binary itself is installed outside the repo, because it is a build
tool rather than project output.

## Build order for a Tk runtime with the default Host

`build/artifacts/em-x11-default-host.js` is a Vite IIFE that creates the
Host when a wasm starts with no user JS. The port injects it through
`--pre-js` only when the file exists, so build it before the runtime.

```
pnpm run build:host
cd apps/tcldide && cmake --build build -j
```

The port adds its `--pre-js` through `process_args`, which Emscripten
calls in the compile phase. CMake compiles and links as two emcc runs, so
that flag never reaches the link. `apps/tcldide/runtime/CMakeLists.txt`
therefore adds the same `--pre-js` to the `tcldide-runtime-tk` link
options, guarded by an existence check.

## Probes

`temp/tk-probe` runs the Tk dialog suite three ways. Each writes a JSON
verdict next to the harness and exits non-zero on a failed check.

| Command | What it covers |
| --- | --- |
| `bash temp/tk-probe/run.sh` | default Host, page and module Worker |
| `bash temp/tk-probe/run-child.sh` | `createEmX11` plus `child_process.spawn` in a Worker |
| `bash temp/wait-probe/run.sh` | wait-core unit suite, no browser Host |

`run-child.sh` loads a Vite bundle of `temp/tk-probe/app-path.ts`, because
the probe imports the TypeScript API under `src/`. Rebuild it after
editing that entry or the API.

```
node node_modules/vite/bin/vite.js build -c temp/tk-probe/vite.app.config.ts
```

A Worker has no `document` and no `HTMLCanvasElement`, so the default
Host checks both constructors through a `typeof` guard and stops the text
input overlay from reaching for a textarea. Without that, the IIFE throws
before the wasm starts.

