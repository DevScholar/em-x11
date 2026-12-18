# MotifWasm

⚠️ This project is in early development and is not yet stable. Expect breaking changes and missing features.

OpenMotif (libXm) compiled to WebAssembly via [EmX11](https://github.com/DevScholar/em-x11), with the classic Periodic Table of Widgets demo. Based on [thentenaar/motif](https://github.com/thentenaar/motif).

![Periodic Screenshot](screenshots/periodic.png)

# Quick start

Run these from the repository root.

```bash
# Build libXm + widget gallery demo
pnpm --filter @devscholar/motif-wasm run build

# Dev server (default Vite port 5173)
pnpm --filter @devscholar/motif-wasm run dev
```

Open `http://localhost:5173/examples/widget-gallery/`. The periodic demo needs the uil compiler, see below.

# Prerequisites

- **WSL** (Linux required — `emcmake`, `bash`, `gcc`)
- Emscripten SDK (`emsdk`), activated
- The parent em-x11 tree (or set `EM_X11_SRC`)

# Building the uil compiler

`scripts/fetch-motif.sh` downloads the GitHub archive of the fork tag. That archive is a git snapshot and carries only tracked files, so the files the uil compiler needs are absent. Upstream generates them at build time and never commits them.

- bison output for `tools/wml/Uil.y`, which is `tools/wml/Uil.c`, `tools/wml/Uil.h` and the `UilLexPars.c` and `UilLexPars.h` symlinks
- wml output for `tools/wml/motif.wml`, which is the fifteen headers `UilSymGen.h`, `UilConst.h`, `UilTokName.h`, `UilKeyTab.h`, `UilUrmClas.h`, `UilSymArTa.h`, `UilSymArTy.h`, `UilSymChCl.h`, `UilSymChTa.h`, `UilSymCSet.h`, `UilSymCtl.h`, `UilSymEnum.h`, `UilSymNam.h`, `UilSymRArg.h` and `UilSymReas.h`
- `localized/util/mkcatdefs` and `gencat` output, which is `clients/uil/UilMsgCatI.h`

Adding only `UilLexPars.h` does not help, because the `yyparse` body is generated as well. The CMake option `EM_X11_MOTIF_UIL` is therefore `OFF` by default. A default build skips the `uil` target and the `generate_periodic_uid` step, and then builds `libXm.a`, the twm artifact and the widget gallery. The periodic demo is not built, because it preloads a UID that only uil produces.

Generate the missing files once with the autotools build, which needs `m4`, `bison`, `flex`, `autoconf`, `automake`, `libtool` and `gencat` on `PATH`.

```bash
cd ignored-area/motif-full
autoreconf -fvi
./configure --disable-static
make -C localized/util mkcatdefs
make -C tools/wml Uil.c Uil.h UilLexPars.c UilLexPars.h
make -C tools/wml UilConst.h UilSymGen.h UilTokName.h UilKeyTab.h \
    UilUrmClas.h UilSymArTa.h UilSymArTy.h UilSymChCl.h UilSymChTa.h \
    UilSymCSet.h UilSymCtl.h UilSymEnum.h UilSymNam.h UilSymRArg.h UilSymReas.h
make -C clients/uil UilMsgCatI.h
```

Then configure with the option on.

```bash
emcmake cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DEM_X11_MOTIF_UIL=ON
cmake --build build -j
```

`scripts/build.sh` keeps a cache that is out of date for this change, so remove `build/` before reconfiguring. When the option is on and a generated file is still missing, configure stops and prints the missing paths instead of failing later inside the compiler.

A tarball produced with `make dist` from the same source also works, because it ships those files. The fork publishes only GitHub source archives, so generating them locally is the route that exists today.

# License

LGPL-2.1-or-later