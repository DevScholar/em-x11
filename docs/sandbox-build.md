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
Host when a wasm starts with no user JS. The Tk link inlines it with
`--pre-js`, so the runtime has to link after the bundle exists.

`apps/tcldide/runtime/CMakeLists.txt` owns that ordering. A custom
command builds the bundle with the Vite already installed under
`node_modules`, and depends on every `src/*.ts` file, `vite.host.config.ts`
and `package.json`. A custom target orders the build before the link,
and `LINK_DEPENDS` makes the bundle a real link input so a rebuilt bundle
relinks the runtime. No manual `pnpm build:host` step remains and nothing
is fetched from the network.

```
cd apps/tcldide && cmake --build build -j
```

The port also adds its own `--pre-js` through `process_args`, which
Emscripten calls in the compile phase. CMake compiles and links as two
emcc runs, so that flag never reaches the link, which is why the link
options add it directly.

Deleting the bundle is safe. The next build regenerates it before the
link runs.

A Worker has no `document` and no `HTMLCanvasElement`, so the default
Host checks both constructors through a `typeof` guard and stops the text
input overlay from reaching for a textarea. Without that, the IIFE throws
before the wasm starts.

## What owns the build order

`apps/tcldide/setup.sh` prepares the Tcl and Tk archives only. It runs
before any wasm link and never touches the Host bundle, so it needs no
ordering change.

`pnpm build` still runs `build:host` after `build:native`. Neither step
consumes the other's output, so the order there is cosmetic. What matters
is the Tk link, and that target now builds the Host itself.

`pnpm build:apps` runs `build:native` first and then each app build. A
clean tree therefore reaches the Tk target with the em-x11 archives
present and lets the target produce the Host. No script needs an extra
step, and no build script fetches anything over the network beyond what
`pnpm install` already fetched.

