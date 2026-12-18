# Fork semantics research

Research date 2026-12-15, last measured 2026-12-18. Work is on a local branch, nothing pushed.

The question is whether HardwareJS style fork support can be added to a stock Emscripten toolchain through an out-of-tree LLVM pass plugin, without editing or rebuilding Emscripten, and without mixing coroutine continuations and JSPI inside one function.

The `temp/` paths below name scratch working copies in the sandbox. Those scripts are not tracked in the repository, so the paths describe where the measurements were taken rather than files a reader can open. The numbers and the conclusions stay.

## Saved sources

The public pages were fetched with curl while this note was written. They are not stored in the repository; each claim below names the page it came from. Playwright was installed as a fallback but no page needed it.

- `hardwarejs-toolchain.html`, `hardwarejs-toolchain.txt` from https://hardwarejs.com/toolchain/
- `hardwarejs-home.html` from https://hardwarejs.com/
- `hardwarejs-runtime.html` from https://hardwarejs.com/hardwarejs/
- `hardwarejs-linux.html` from https://hardwarejs.com/linux/
- `hardwarejs-contracts.html` from https://hardwarejs.com/contracts/
- `hardwarejs-status.html` from https://hardwarejs.com/status/
- `brintos-explore.html` from https://brintos.io/explore
- `brintos-why-real-linux-on-wasm.html`, `brintos-why-real-linux-on-wasm.txt` from https://brintos.io/blog/why-real-linux-on-wasm
- `cloudflare-rust-workers-emscripten.md` from https://blog.cloudflare.com/rust-workers-emscripten-target
- `binaryen-JSPIHooks.cpp` from the `version_132_jspi_hooks_1` tag of https://github.com/guybedford/binaryen
- `emscripten-libjspi.c` from the `6.0.10-cf.emscripten` tag of https://github.com/guybedford/emscripten
- `wasm-bindgen-emscripten-guide.md`, `wasm-bindgen-jspi-guide.md` from https://github.com/rustwasm/wasm-bindgen

## HardwareJS mechanism

HardwareJS does not implement fork inside Emscripten. The toolchain page is explicit that the shipped system does not use Emscripten, Binaryen, Asyncify, or JSPI. It uses a pinned brintOS LLVM 22 fork, a custom linker driver named `wasmld`, and an out-of-tree whole-module pass.

The build keeps LLVM bitcode until the end. Clang compiles each source file to bitcode, `llvm-link` merges the application, runtime and libc closure, the pass runs once over the merged module, and `wasm-ld` emits the final wasm. The merged view is required because the pass follows suspension reachability through direct and indirect calls.

Suspension is published as a call graph property. A marker macro on a function declares that it may suspend and seeds a transitive transformation wave. Callers that can stay live over a park must be transformed too. A second macro is a reviewed carve-out. Shapes the pass cannot prove safe stop the link with a reason attached.

The transformation uses LLVM coroutine intrinsics. The pass prepares each suspendable function, keeps live values in the coroutine frame, records the resume identity, lowers the frame with `CoroSplit`, and emits a flat in-wasm trampoline that drives child frames. No JavaScript or engine stack is used to rebuild continuation depth. The frame also carries relocation descriptors for pointers, although production fork currently copies at zero relocation delta.

Fork is then a memory copy. Because a suspended task's continuation is ordinary linear memory, `do_fork` copies the region into the child address space and resumes both halves independently. The parent returns the child pid and the child returns zero from the same call. The brintOS article states the reason directly. The engine stack switching API is deliberately one-shot, a stack can be suspended and resumed once but not duplicated, while fork requires exactly that duplication.

Two constraints from the page matter for em-x11.

- The pass and the LLVM fork are one versioned lineage. Stock Clang is not interchangeable.
- LLVM pass plugins have no stable cross-version ABI. A plugin must be built against and loaded by the exact LLVM checkout used for compilation.

## What a stock Emscripten plugin can do

The installed toolchain is Emscripten 5.0.3, the version pinned by pyodide main. Its clang reports `23.0.0git` at commit `e5927fecf8a6ce89e1a4eac5b828e7d42676452a`. The binary is 144 MB, statically linked, and exports 56962 dynamic symbols, including `llvm::PassPlugin::Load` and the `PassBuilder` methods. It accepts `-fpass-plugin=<so>` directly, and `emcc` forwards the option without needing `-Xclang`.

That makes a compile-time plugin possible. A module pass registered through `registerPipelineStartEPCallback` runs once for every translation unit that emcc compiles. It sees the module before optimization, can inspect or rewrite IR, and does not require a patched Emscripten.

It does not make a HardwareJS style whole-module pass possible at link time. `emcc` compiles each source with clang, then links with `wasm-ld`. The linker does not invoke clang, so `-fpass-plugin` is not loaded during the link. A merged-program pass cannot run there. Reaching that point needs a wrapper driver that calls `emcc -emit-llvm -c` for each object, then `llvm-link`, then `opt` with the plugin, then `wasm-ld`. That keeps Emscripten source untouched, but it is a custom link pipeline, not a single plugin flag.

There is also a hard ABI lesson in the verification section. Headers from LLVM 23.1.0 compiled and loaded, but the pass read empty module and function names from the 23.0.0git clang. The plugin must be built from the exact commit headers, including generated `.inc` files.

## JSPI lifecycle hooks

JSPI is not an LLVM feature and has no LLVM pass. Clang emits ordinary wasm imports and exports. The lifecycle is attached after linking, at the wasm level.

In the patched Emscripten frontend, `libjspi` exports four functions with fixed signatures.

```text
__jspi_enter:   [] -> [i64 token]
__jspi_exit:    [i64 token, i32 error] -> []
__jspi_suspend: [] -> [i64 token]
__jspi_resume:  [i64 token, i32 error] -> []
```

The link driver appends `--translate-to-exnref` when needed and then `--jspi-hooks` to the Binaryen pass list. It passes the export and import name sets as pass arguments. The Binaryen pass wraps every promising export with enter and exit, and every suspending import with suspend and resume. The token returned by the before hook is stored in a wasm local, which JSPI preserves across suspension, and handed to the after hook. The wrapper never interprets it. On an exceptional completion the after hook receives `error=1` and the exception is rethrown unchanged.

wasm-bindgen has a second implementation of the same protocol written in Rust over walrus, not Binaryen and not LLVM. Its `jspi_hooks` transform is the counterpart of Binaryen's `--jspi-hooks`. On the Emscripten target it only wraps `#[wasm_bindgen(jspi)]` exports and `#[wasm_bindgen(suspending)]` imports with the same four hook calls, because Emscripten owns the fibers. On other targets it instead evacuates the shadow stack to the heap around each suspension.

The feature is experimental and not in stock Emscripten 5.0.3. The settings file has `JSPI`, `JSPI_EXPORTS` and `JSPI_IMPORTS`, but no `JSPI_HOOKS`. The bundled Binaryen is version 128 and its `wasm-opt --help` has no `jspi` entry. The wasm-bindgen guide requires Emscripten 6.0.10 with the hooks and a custom Binaryen 132 release for `--jspi-hooks`.

## Several JSPI runtimes and thread locals

`libjspi` supports more than one consumer inside one instance. The registry is a `_Thread_local` array of `jspi_registration` entries, each holding a callback and an event mask, with `JSPI_MAX_HOOKS` slots. `jspi_register` appends to it. Each live fiber record holds a token array indexed by registration, so every registered runtime gets its own token for the same fiber. Enter, exit, suspend and resume dispatch the event to every registration whose mask matches.

The current fiber is kept in a wasm global named `__jspi_cur_fiber`, which the source notes is per instance and therefore per thread. Without `REENTRANT_JSPI` all fibers share the module shadow stack. With it, every promising activation gets its own allocated shadow stack and the stack pointer and limits are switched at the four events. Stock Emscripten 5.0.3 has only `JSPI`, `JSPI_EXPORTS` and `JSPI_IMPORTS` in `src/settings.js` and no `REENTRANT_JSPI`, and the two channel measurement below matches the shared shadow stack line, one C stack pointer for every activation.

The thread-local problem appears when a JSPI suspension is confused with a thread switch. Cloudflare and Tokio documented it during the Emscripten target work. Tokio tracks its runtime context in a thread local, but a JSPI stack switch is not a thread switch, so a suspended stack and a newly entered stack share the same thread-local runtime context. The old context still believes it is entered, and a new wasm call panics as a nested runtime. Their fix is to swap the thread-local context on every enter, exit, suspend and resume. They describe the result as cooperative time-multiplexed threading, where each suspended stack carries its own runtime context.

The current wasm-bindgen Tokio integration takes a narrower route. The guide says the runtime stays entered on the thread while its activation is parked, so only one such invocation can be in flight. A second `jspi, experimental_tokio` export called before the first settles panics as a nested runtime.

For fork this is the important part. Any state that a process expects to be private, including libc thread locals, errno, the Tokio runtime context and language runtime state, has to travel with the copied continuation. A wasm global or a JS side table is shared by parent and child and cannot represent two live processes. HardwareJS avoids this by making the continuation and its frame data ordinary linear memory, then copying the address space.

## Minimal verification

The probe plugin is in `temp/llvm-pass-probe/`. `forkable_probe_pass.cpp` is a real LLVM `ModulePass`. It prints the module identifier, the function count and each function name, and registers itself through `registerPipelineStartEPCallback` so it runs without a custom pass pipeline argument. `empty_plugin.c` is a smaller probe that uses no LLVM headers and only verifies the loader and registration callback.

Build and run:

```sh
source /workspace/emsdk/emsdk_env.sh
cd temp/llvm-pass-probe
bash build_pass.sh
emcc -fpass-plugin=$PWD/forkable_probe.so -O1 hello.c hello2.c -o /tmp/probe.html
```

Observed output:

```text
[forkable-probe] module hello.c functions 2
[forkable-probe] def add
[forkable-probe] def main
[forkable-probe] module hello2.c functions 1
[forkable-probe] def multiply
```

The same output appears with `-O0`, and with a single translation unit. The pass runs once per translated source file. It does not run again during the link, which confirms the link-stage gap described above. The full transcript is in `temp/llvm-pass-probe/verification.log`.

The loader probe also confirms that emcc accepts the flag in both forms.

```text
emcc -Xclang -fpass-plugin=$PWD/empty_plugin.so -c hello.c
emcc -fpass-plugin=$PWD/empty_plugin.so -c hello.c
```

Both print the `llvmGetPassPluginInfo` and registration callback markers.

## Bitcode link driver

`temp/link-driver/` contains a four stage driver that keeps LLVM bitcode until the final link and runs a whole-module pass on the merged program. The program has two translation units. `alpha.c` defines `child_value` returning 7. `beta.c` defines `entry` calling `child_value` and adding 1. The pass rewrites the constant in `child_value` to 42, so the final wasm exposes 42 from `child_value` and 43 from `entry`. A compile-time only pass cannot produce the second number because the two functions never share a module.

```sh
bash temp/link-driver/build_pass.sh
bash temp/link-driver/run_link_driver.sh
```

The driver runs these commands.

```text
emcc -emit-llvm -c alpha.c -o alpha.bc
emcc -emit-llvm -c beta.c -o beta.bc
llvm-link alpha.bc beta.bc -o merged.bc
opt --load-pass-plugin=forkable_link_pass.so --passes=forkable-rewrite merged.bc -o rewritten.ll
wasm-ld --no-entry --export-all rewritten.ll -o final.wasm
node check.mjs final.wasm
```

Observed output.

```text
[forkable-link] module .../merged.bc functions 2
[forkable-link] def child_value
[forkable-link] def entry
exported child_value() = 42
exported entry() = 43
PASS the linked pass rewrote the merged module
```

Two version problems appeared while building this driver.

- The release `lld`, `wasm-ld` and `ld.lld` from LLVM 23.1.0 link against libicu 70. This host ships libicu 76 and no package manager access for a matching install. Pointing the soname at 76 fails on the versioned symbol `UCNV_FROM_U_CALLBACK_STOP_70`. The pipeline uses the Emscripten `wasm-ld` from LLVM 23.0.0git instead, which accepted the textual IR produced by the 23.1.0 `opt`.
- The release `opt` is built against libstdc++ while the Emscripten clang is built against libc++. A plugin that registers any callback through `PassBuilder` crosses a `std::function` boundary, so the plugin must use the same C++ runtime as the host binary. The link stage plugin links against libstdc++ headers extracted from a Debian package, the compile stage probe links against libc++. Using the wrong runtime crashes inside `free` during plugin registration. That means the compile stage and the link stage need separate plugin builds even for the same LLVM version.

The load time is another constraint. A plugin built from the 23.0.0git headers and loaded into the 23.1.0 `opt` registers without a diagnostic and then its pipeline callback never runs. A plugin built from the 23.1.0 headers and loaded into the 23.0.0git clang aborts with `LLVM ERROR: out of memory`. Neither combination is usable.

## Coroutine toy

`temp/coro-toy/` measures how much of the HardwareJS transformation stock LLVM 23 can support. The baseline is a plain C++20 coroutine compiled by emcc. Pass version 0.2 handles any number of suspend points in structured control flow, propagates suspension over the direct call graph, reports indirect sites it cannot transform, and keeps the result and done state inside the coroutine frame.

```sh
bash temp/coro-toy/run_transform.sh
bash temp/coro-toy/run_shapes.sh
bash temp/coro-toy/run_indirect.sh
bash temp/coro-toy/run_frame_copy.sh
bash temp/coro-toy/run_fork.sh
bash temp/coro-toy/run_fork_libc.sh
bash temp/coro-toy/run_fork_heap.sh
bash temp/coro-toy/run_fork_tree.sh
bash temp/fork-cmake-check/run_check.sh
```

The baseline uses `std::suspend_always` twice and runs through `run_toy(20) = 63`. Its pre-split IR from `-Xclang -disable-llvm-passes` shows the shape the pass must imitate. The frame is 32 bytes from `operator new`, the resume entry sits at offset 0, the destroy entry at offset 4, the index at offset 8 and the promise at offset 12. After `CoroSplit` the helper functions are plain wasm functions and the handle is an ordinary pointer into linear memory. This is the same representation the brintOS article describes for suspended tasks.

The pass analyses the merged module in four steps. A function that calls `forkable_suspend` is a marker function. A function that calls a marker function is suspendable too, and this propagates over direct calls to a fixed point. The address taken set is every defined function used as a value, not as a call target. An indirect call is resolved by function type over that set. If a possible target is suspendable, the site is recorded.

The transform runs in reverse call order so callees are lowered before their callers. For each suspendable function the pass moves the body into `<name>.coro`, adds a promise of type `{i32 done, i32 result, ptr child, ptr next}` and the usual `coro.id`, `coro.size`, `coro.begin` prologue. Every marker call is replaced by `coro.save` and `coro.suspend` with a switch, which works in loops and branches. Every direct call to a suspendable callee creates the child frame, stores the handle in the caller promise and parks. The caller resumes only after the child reports done, and then reads the finished result from the child promise. Every return stores its value through a phi into the promise and joins a single cleanup block with a fallthrough `coro.end`. The original function is rebuilt as a driver with the original signature, and the driver calls `forkable_drive_frame`, which walks the frame tree.

The promise lives in the frame. The driver reads `coro.promise` and `CoroSplit` lowers it to a frame offset, which is 8 with promise alignment 4. The frame for the single marker test is 24 bytes, the resume entry at offset 0, the destroy entry at offset 4, the promise at offset 8, the spilled local at offset 16 and the resume index at offset 20. No module global holds result or done state any more.

`run_transform.sh` covers the simple case where `toy_entry` calls `toy_leaf`, which has the marker. Both functions become coroutines and `toy_entry` reaches `toy_leaf` through a child frame. Observed output.

```text
[forkable-coro] driver toy_leaf
[forkable-coro] prepared toy_leaf
[forkable-coro] driver toy_entry
[forkable-coro] prepared toy_entry
[forkable-coro] summary 2 suspendable functions
toy_entry(20) = 63
toy_entry(1) = 6
emcc linked toy_entry(20) = 63
PASS the transformed module links through the stock emcc driver
```

`run_shapes.sh` covers two markers in one straight line block, a marker inside a loop with a phi and a back edge, a function with three returns where only one suspends, and a function with no marker that calls a suspendable function. All six functions in the test are transformed. Observed output.

```text
[forkable-coro] prepared two_points
[forkable-coro] prepared in_loop
[forkable-coro] prepared branchy
[forkable-coro] prepared chain
[forkable-coro] prepared run_shapes
[forkable-coro] summary 7 suspendable functions
run_shapes(5) = 112
PASS multi suspend, loops, branches and propagation all agree
```

`run_indirect.sh` covers a function pointer table whose entries are a marker function and a plain function. The file is built twice. The strict pipeline `forkable-coroutinize` stops with a reason.

```text
[forkable-coro] bounded indirect_entry reason indirect call may reach suspendable table_leaf
LLVM ERROR: forkable: an indirect call may reach a suspendable function. Rebuild with forkable-coroutinize-bounded to run the callee to completion
```

The bounded pipeline `forkable-coroutinize-bounded` keeps the indirect call as it is, calls the driver of the target, and finishes the call synchronously.

```text
[forkable-coro] summary 2 suspendable functions
indirect_entry(10, 0) = 21
indirect_entry(10, 1) = 15
indirect_direct(10) = 21
PASS bounded indirect calls and direct trampolines agree
```

The module also carries a summary of the wave so a later link step or runtime can read the set without redoing the analysis. `forkable_suspendable_table` is an array of driver pointers, `forkable_suspendable_flags` carries one word per entry, and `forkable_suspendable_count` is the length. The flag bits are 1 for a direct marker, 2 for an address taken function and 4 for a function that became suspendable through a caller. The three globals are kept through `llvm.used`, and a `!forkable.suspendable` named metadata node carries the names.

`run_frame_copy.sh` copies a parked frame byte by byte and resumes the parent and the copy independently. The copy is patched at the frame offset that holds the spilled local, and both results are read from the frame promise. The result is `run_frame_copy(20) = 63300`, which encodes parent 63 and clone 300. A copied frame is a live continuation in this toy. The offsets are hardcoded in the test because the frame layout is not a stable ABI. Adding a promise moved the spilled value from offset 8 to offset 16 during this work.

LLVM constraints found while building the toy.

- `CoroSplit` refuses to run before `CoroEarly`. Running only the split pass prints `cannot run CoroSplit before CoroEarly` and leaves the module with an unsplit coroutine.
- Only one `coro.end` per coroutine may be marked as fallthrough. The correct shape is a single shared cleanup block with `coro.end` and unwind false. Every suspend and every normal return branches to that block. Marking a separate suspend exit with unwind true turns the suspend into a destroy path, so the resume function sets the done flag and becomes unreachable instead of returning to its caller.
- Before that shape was fixed, only the first suspend in the ramp actually parked. Later suspends fell through inside one resume call and the value based tests still passed. The fork demo exposed it because the fork point was the second suspend.
- Stock passes do not lower `coro.done`, `coro.resume` and `coro.promise` in a module without a coroutine, so the driver intrinsics survive a separate `cgscc(coro-split)` run. `CoroSplit` does lower them across the whole module when at least one coroutine is present, and `coro-cleanup` lowers the remaining `coro.subfn.addr`. The pass therefore adds a temporary placeholder coroutine, runs the pipeline once more after all drivers exist, and deletes the placeholder.
- `CoroSplit` under the module to post order adaptor skips an internal coroutine that has no uses. The pass keeps a temporary internal global pointing at the coroutine during the split and removes it afterwards.
- `Function::splice` moves blocks without remapping arguments, so a naive body move leaves references to the source function arguments and the verifier rejects the module. The pass remaps every argument after the move.
- The frame layout is implementation defined. The promise offset depends on the promise alignment, and the spill offsets depend on the shape. Any code outside the pass that reads a frame must be regenerated when the pass changes.
- An indirect call cannot park its caller without knowing the target. The pass reports the site and stops in strict mode, or runs the callee to completion in bounded mode.
- A cycle in the suspendable call graph cannot be ordered. Strict mode stops, bounded mode leaves the back edge as a driver call and notes it.

## Fork primitive

`temp/coro-toy/` now contains a working fork primitive. The program, the kernel and the pass are compiled in the stock pipeline and the kernel is plain C linked into the same module. `kernel.c` holds the process table and the image store. `fork_program.c` is the user program. Both are compiled with `emcc -emit-llvm -c`, merged with `llvm-link`, transformed with the plugin and linked with `wasm-ld`.

```sh
bash temp/coro-toy/run_fork.sh
```

The exit protocol is a per process control block outside the process image. `microkernel_fork` is rewritten by the pass into a request call, a suspend, and a result read after the resume.

```text
call void @microkernel_request_fork()
%save = call token @llvm.coro.save(ptr %handle)
%state = call i8 @llvm.coro.suspend(token %save, i1 false)
switch i8 %state, label %exit [ i8 0, label %fork.resume
                                i8 1, label %exit ]
fork.resume:
%pid = call i32 @microkernel_fork_result()
```

The parent parks, the kernel copies the whole active image into a child slot at the same base, sets the parent result to the child pid and the child result to zero, and enqueues both. Since the copy happens after the parent has parked, the child resumes at the `fork.resume` block with the same frame bytes. Only the kernel control block differs, so the same call returns the child pid in the parent and zero in the child. A process exits when its root frame completes. The exit code is read from the root promise and stored in the control block, and `microkernel_exit(pid)` returns it after the run.

The scheduler keeps up to eight process images of 64 KiB, a runnable queue, and a current process index. Each process also owns a shadow stack of up to sixteen frame handles. A turn loads the process image into the active region, resumes only the handle on top of that stack, and saves the image again. A callee call site parks with the child handle in the caller promise, so the next turn pushes the child and resumes it instead of the caller. When a frame completes its handle is popped and the parent is resumed, which reads the finished result. The tree depth is therefore a number in the kernel control block, and the frames below the top never appear on the wasm call stack. A fork request sets a kernel flag, so the scheduler tells a fork apart from an ordinary suspend. The first forked child is scheduled before its parent.

```text
call.site:                      ; the caller parks instead of driving the child
  %child = call ptr @leaf.coro(i32 %value)
  store ptr %child, ptr %promise.child
  %state = call i8 @llvm.coro.suspend(token %save, i1 false)
  switch i8 %state, label %coro.exit [ i8 0, label %child.rest ]
child.rest:                     ; reached only after the child reported done
  %child = load ptr, ptr %promise.child
  store ptr null, ptr %promise.child
  %child.promise = call ptr @llvm.coro.promise(ptr %child, i32 4, i1 false)
  %result = load i32, ptr %child.result.slot
```

`run_fork_tree.sh` forks three frames deep. `process_main` calls `middle`, `middle` calls `leaf`, and `leaf` suspends and then forks, so the kernel has to schedule three separate handles and still copy one image at the fork point. Observed output.

```text
[forkable-coro] summary 3 suspendable functions
PASS no resume function drives another frame
parent exit 122
child exit 124
shadow stack depth 3 3
depth overflow 0
PASS a fork three frames deep returns to both processes
```

The numbers come from a counter that starts at 5. The parent adds 1 in the leaf, the child adds 2, then `middle` adds 10 and `process_main` adds 100. One process with a lost fork would give a single exit of 124, so two exits with 122 and 124 show that the fork reached the kernel from the deepest frame. A text check in the same script confirms that no `.resume` function calls `llvm.coro.resume`, which is what it means for the tree to be off the wasm stack.

A directly called suspendable function has no kernel, so its driver calls the emitted `forkable_drive_frame`. That helper resumes the top handle, drives a parked child before resuming the parent and loops until the frame reports done. It recurses, so in the driver path the tree depth still costs wasm stack. The kernel path does not recurse.

The two process demo allocates one int on the process heap, calls a suspendable helper, forks, and the child forks again. The helper forces a second registered frame before the fork. Observed output.

```text
parent exit 23
child exit 25
grandchild exit 31
frame counts 2 2 2
walk counts 2 2 2
shadow stack depth 2 2
private regions 1 bytes 4 overflow 0
debug requests 2 pending 2
PASS three processes returned with separate heap and separate globals
```

The numbers are the address space evidence. The shared int is 11 after the helper. The parent adds 1, the child adds 2 and the grandchild adds 3, so the same pointer address holds 12, 13 and 16 in the three processes. The file scope counter starts at 10, and the same three processes add 1, 2 and 3 to their own copy, which gives 11, 12 and 15. Each exit code is the heap value plus the counter, so 23, 25 and 31 carry both halves of the address space. The frame registry lives in the first bytes of every image, so a copied image carries the same two frames. `microkernel_frames` reads the header count and `microkernel_walk` walks the promise list, and both report two for every process.

Frames are registered by the pass. The prologue calls `microkernel_register_frame`, which links the frame into an image local list through a `next` field in the promise. When a caller creates a child frame, the child handle is stored in a `child` field in the caller promise instead of an anonymous spill slot, so a relocation pass can find it at a known offset. The kernel never reads the frame layout itself. It calls `forkable_frame_promise`, `forkable_frame_resume`, `forkable_frame_done`, `forkable_frame_result` and `forkable_frame_child`, which the pass emits and lowers with `coro.promise` and `coro.resume`.

All copies are at zero delta. The active image, every saved image and every frame occupy the same addresses, so no pointer inside a frame or a registry link needs relocation. This is the same shortcut the brintOS article describes for production fork. A nonzero delta copy cannot be executed in a stock single memory module, because the compiled code addresses frames at one base. Running a child at a different base would need base relative addressing or a second memory and a second module instance. The `child` and `next` promise fields are the fixed slots a future relocation pass would use, but this increment does not run at a nonzero delta.

The image was the heap only in the first version, so an ordinary C global lived in the data segment outside it and a parent and a child shared it without any visible sign. The pass now lists every mutable global it can see in a descriptor table, and the kernel copies those byte ranges with the image.

```text
@process_counter = internal global i32 5, section "microkernel_private"
@forkable.private.regions = constant [1 x { ptr, i32 }] [{ ptr, i32 } { ptr @process_counter, i32 4 }]
@microkernel_state_private_regions = constant ptr @forkable.private.regions, align 4
@microkernel_private_region_count = constant i32 1, align 4
```

The linker resolves the table, so the kernel never needs the data layout. It reads the address and the size of each global, and two small loops copy the bytes into the process slot at every switch and back out at every load. `kernel.c` marks its own mutable globals with `__attribute__((section("microkernel_shared")))`, and the pass skips that section, constants, declarations and `__stack_pointer`. Everything else changes per process. The linker puts the program globals in a `microkernel_private` data segment and the kernel state in a `microkernel_shared` segment, so the split is visible in the module.

`fork_program.c` now sets a plain file scope `static int process_counter` and adds 1, 2 and 3 in the parent, the child and the grandchild. The exit codes become 23, 25 and 31, which is the same heap arithmetic as before plus a global that starts at 10 in each process. Running the same program with the two copy calls removed in a scratch copy gives 25, 29 and 32, because the child then reads what the parent left behind. The exit codes therefore tell a shared global apart from a copied one.

The final link is a separate question. `wasm-ld` rejects any transformed module that calls libc, because `strlen` stays undefined in bitcode. `emcc` links the transformed bitcode and brings libc in afterwards, and it never sees the suspend points. `fork_libc.c` suspends inside a function that calls `strlen`, and the run gives parent 7 and child 8 with one private region of 4 bytes, so a real libc call and a suspend point can share one function.

Libc state is the second half of the address space. Its globals are linked after the pass, so no descriptor covers them, and its malloc arena lives above `__heap_base` in plain linear memory. The kernel copies both anyway. The static span runs from the lowest mutable program global to `__heap_base`, minus the shared section, and the arena runs from `__heap_base` to the current `sbrk` break. Both bounds come from linker symbols, so the kernel never knows a libc layout.

```text
static span   [min(private region), __heap_base) minus microkernel_shared
malloc arena  [__heap_base, sbrk(0))
```

`fork_heap.c` allocates a block before the fork, sets `errno`, seeds `rand` and then forks. The child changes the block and `errno`, and the parent leaves both alone, so a shared value shows up directly. Both processes then call `rand` once and `malloc` once, so a shared seed or a shared cursor changes the two results. Observed output.

```text
parent exit 3711 errno 3 rand 7 offset 1 block 1
child exit 2712 errno 2 rand 7 offset 1 block 2
libc mode 1 static bytes 1388 arena bytes 5200 overflow 0
PASS libc globals and the malloc arena belong to one process
```

The exit code packs four fields. The parent reads errno 3 from before the fork while the child reads its own 2. Both draw the same number from the seed, which means neither advanced the other state. Both allocate at the same offset from their own block, which means the cursor was restored rather than shared. The block itself reads 1 in the parent and 2 in the child, which is the same evidence the earlier image test used for the toy heap. Running the same program with the copy disabled in a scratch copy gives errno 2, rand 4, offset 3 and block 2 in the parent, so each of the four fields detects sharing on its own.

The kernel asks for the libc path at runtime. `__heap_base` and `sbrk` are weak, so the wasm-ld tests without libc resolve them to zero and keep the descriptor copy. The emcc tests take the span path and report `libc mode 1`.

Limits of the current primitive.

- The libc arena copy is capped at `MICROKERNEL_ARENA_MAX`, which is 1 MiB by default, and the static span at 8 KiB. A fork whose break is past the cap reports `ENOMEM` instead of starting a child. A process that allocates past the cap after a fork still shares the region above it with its live children.
- The span starts at the lowest mutable program global, which the linker places before the libc statics because the program object precedes the archive. A program with no mutable global in the data section would move that start.
- The scheduler is cooperative and single threaded. Only one process runs at a time and a process switches only at a suspend.
- The image size is fixed at 64 KiB, the process table has eight slots and the shadow stack holds sixteen frames.
- The exit code is a single i32 per process. Status and file descriptor tables are placeholders.
- The kernel assumes the promise sits at frame offset 8. The helpers isolate the kernel from it, but the pass and the kernel still share the promise layout by hand.
- A global that must be shared has to sit in `microkernel_shared`. The default is per process, so shared kernel state needs the attribute.
- A fork reached from `forkable_drive_frame` does not fork, because the driver path has no kernel. The walk resumes the frame and the `fork.resume` block sees the default result of zero.
- The kernel is not a member of `libX11.a`. The pass builds the per process region tables from the module it transforms, so each fork target compiles the kernel into its own module. A program that calls `fork` without the pass still reaches the libc stub and gets minus one.
- `EM_X11_BUILD_THIRD_PARTY=OFF` skips `examples/fork-hello`, which links Xaw, but the build still needs the host `opt`, `llvm-link`, `llvm-dis` and the LLVM headers, because the plugin is part of the default build.
- The port script cannot run the pass from a link flag, because the transform has to happen over the whole program before the link. `tools/ports/em_x11.py` exports the kernel, the header, the plugin and the CMake module through `fork_pieces()` for a build that runs the pipeline itself.

## Fork in the library

The kernel moved from `tools/fork-pass/kernel.c` to `native/em_x11/fork_kernel.c` and is now part of `libem_x11`. The file lives under `native/`, `native/CMakeLists.txt` owns it, and every fork target compiles it into its module. Its public entry points are in `native/include/em_x11/fork.h`. The pass plugin stays in `tools/fork-pass/`, because it is a toolchain plugin rather than library code.

The kernel cannot go into an archive on its own. The pass walks the globals of the module it sees, writes one table of per process regions and one of shared regions, and the kernel reads both through `microkernel_state_private_regions` and `microkernel_shared_regions`. The tables describe that one module, so the kernel has to be compiled into it. `native/CMakeLists.txt` owns the source and exports it on the `em_x11_fork` component, and `em_x11_add_fork_source` adds it to every fork target. A program names only its own sources.

```cmake
include(em_x11_fork_pass)
em_x11_add_fork_source(fork-hello ${CMAKE_CURRENT_SOURCE_DIR}/fork_program.c)
```

The pass is part of the default build. `EM_X11_FORK_PASS` is gone, and nothing about fork sits under `EM_X11_BUILD_THIRD_PARTY`. Configure always runs the host tool checks, and the build always produces `build/fork-pass/forkable_coroutinize.so`. `EM_X11_BUILD_THIRD_PARTY=OFF` still builds the archives and the plugin. `examples/fork-hello` links Xaw, so the demo itself is built only when the third party libraries are.

The plugin is built by CMake with the host C++ compiler against the LLVM headers of the `opt` release, and the build ends with one `opt` run that loads it over a two line module. The build caches the plugin in `build/fork-pass/` with a sentinel that records the LLVM version, the digest of the pass source and the compile flags. A build reuses the plugin when all three match, rebuilds it against the `opt` it found when one changed, and prints which of the two happened with the LLVM version. Configure stops only when a tool is missing, and a failed compile or a plugin `opt` cannot load stops the build with the output. `docs/sandbox-build.md` lists the tools and the search order.

The pipeline is unchanged. Each source is compiled with `emcc -emit-llvm -c`, `llvm-link` merges them with the kernel, `opt` runs `forkable-coroutinize`, and the result is compiled back to an object that the stock `emcc` link picks up. `EM_X11_FORK_PLUGIN` is the build tree path, and `EM_X11_FORK_OPT`, `EM_X11_FORK_LLVM_INCLUDE` and `EM_X11_FORK_HOST_CXX` are the overrides. `cmake/em_x11-config.cmake` exports the same pieces for `find_package`, and `tools/ports/em_x11.py` returns them from `fork_pieces()`.

`examples/fork-hello/` is the reference target. `fork_program.c` holds the fork client, `hello.c` is the window, and `main` forks before it opens the display and shows both exit codes in the title and the drawing. The target uses the same `em_x11_finalize_demo` call as every other demo, so the pass and `emcc` share one link step.

```sh
emcmake cmake -S . -B build -G Ninja
cmake --build build --target fork-hello
```

The pass runs on the target sources, which `build/examples/fork-hello/fork-hello.forkpass/` shows with `fork_program.bc`, `kernel_fork_kernel.bc`, `merged.bc`, `transformed.bc` and the final object. The transformed module has `process_main`, `process_main.coro` and its `resume`, `destroy` and `cleanup` bodies, sixteen `fork.resume` references and two `microkernel_run` references.

The stock demo targets are built for `web,worker`, so the project binary does not run under Node. The same object, linked once more with `-sENVIRONMENT=node` and the same port flags, runs and prints the fork pair.

```text
fork-hello: parent 12 child 11
main returned 0
```

### Integration measurements

Measured 2026-12-18 with the host `opt` 23.0.0git from the environment cache.

- The default configure and build, `emcmake cmake -S . -B build -G Ninja` then `cmake --build build -j 8`, ran 392 targets and exited 0. `build/artifacts/fork-hello/` holds `fork-hello.js` and an 11 MB wasm.
- The pass ran once over the target and left `fork_program.bc`, `kernel_fork_kernel.bc`, `merged.bc`, `transformed.bc` and the object in `build/examples/fork-hello/fork-hello.forkpass/`. The module has one suspendable function, `process_main`, a private region table of one entry and a shared table of 90.
- The plugin was built and loaded before the link, `build/fork-pass/forkable_coroutinize.so` next to the `probe.bc` the load check wrote.
- The library-only build, `-DEM_X11_BUILD_THIRD_PARTY=OFF -DBUILD_EXAMPLES=OFF`, ran 79 targets and exited 0. It produced the archives and the plugin.
- The plugin cache behaved as intended. A build with no sentinel printed `rebuilding for LLVM 23.0.0git` and wrote one, the next build printed `reusing ... for LLVM 23.0.0git`, and an `opt` that reports 23.1.0 printed `rebuilding for LLVM 23.1.0git` and then reused that copy. Pointing the build back at 23.0.0git rebuilt it again.
- Configure stops when a tool is missing. With `EM_X11_FORK_OPT` unset and no `opt` on `PATH` it printed the missing `opt` message with the install steps, and with a headers path that does not exist it printed the header message. A compiler that emitted a shared object without the plugin entry point failed the build with the loader output and left no sentinel.

The fork acceptance ran outside the tree, 8 scripts and 23 checks, all passing, all through plain `opt` with no `-disable-verify`.

- The three scripts from the archive mirror, exit return, stdio exit and wait in ramp, passed their 18 checks.
- Five cases written for this round passed. They cover `fork` with `pipe` and `waitpid`, an in-module `exec`, `SIGUSR1` delivery through `kill`, a nested fork where the child forks again, and nested frames that wait two calls deep.

The browser check served `dist` from a static preview and used the installed Chrome.

- `glx-gl4es` painted its triangle with no page error.
- `glxgears-gl4es` rendered and kept animating, 120 FPS over five seconds.
- `fork-hello` forked, both processes took one press each, and it painted `parent exit 22 child exit 21`. A press adds ten to the counter of the process that took it, so the two numbers are the two processes' own counters.

### Browser check

The dev server serves the demo at `/examples/fork-hello/` from the HTML that `vite.config.ts` generates for Layer 1 targets, so no page had to be written by hand. Two pieces were missing in the sandbox and both were installed without touching the lockfile or `package.json`. Vite came from `npm install --no-save --no-package-lock vite@5`, and the default host bundle came from `vite build -c vite.host.config.ts`, which writes `build/artifacts/em-x11-default-host.js`. The demo has to be configured again after that bundle appears, because `em_x11_finalize_demo` adds the `--pre-js` flag only when the file already exists.

```sh
bash temp/fork-browser/run_browser.sh
```

```text
console log: fork-hello: parent 12 child 11
drawn text
parent exit 12   child exit 11
PASS both fork exit codes reached the canvas in headless Chrome
```

The check drives the page over the Chrome DevTools Protocol from `temp/fork-browser/check_browser.mjs`, so it needs no Playwright package, only the Chromium that Playwright already left in its cache and the `WebSocket` that Node 22 ships. The assertion is on the picture, not on the console line. `XDrawString` reaches the canvas through `ctx.fillText`, and the host draws into an offscreen pixmap canvas, so the hook wraps `fillText` and `strokeText` on both `CanvasRenderingContext2D` and `OffscreenCanvasRenderingContext2D` and records every string. The demo window shows `parent exit 12   child exit 11`, which is the two exit codes the kernel returned. A screenshot is written to `/tmp/fork-browser/fork-hello.png` for the record.

The demo has no interactive controls, so there was nothing to enlarge for automation. The check clicks nothing and reads state instead.

`temp/fork-cmake-check/` is still there as the fast headless path, since it needs no third party sources and finishes in seconds.
```sh
bash temp/fork-cmake-check/run_check.sh
```

```text
fork-hello parent 12 child 11
PASS the fork pass runs through cmake, emcc and the stock link
```

The number comes from the demo counter that starts at 10 and adds 2 in the parent and 1 in the child.

One bug came out of this shape. A fork that is the first suspend point of a function runs `microkernel_request_fork` during the ramp, before the kernel starts, and the per turn reset of the flag threw the request away. The kernel now checks the flag before resuming a frame, so a pending fork from the ramp is copied before the frame runs again. The toy demos never hit this, because their first suspend was always a marker or a callee call.

## Frame suspension and JSPI

One function uses either copied frames or JSPI, never both. A frame park saves a live frame into the image and returns to the kernel, while a JSPI park unwinds the whole wasm stack and hands control back to the JavaScript event loop. The two cannot share one activation, so the pass now refuses the mix instead of producing a module that fails at run time.

The pass treats `emscripten_sleep` and `emscripten_yield` as JSPI calls and counts them in its summary line. A function that holds a frame marker and also parks through JSPI stops the build, and so does a JSPI function that would need a copied frame because a suspendable callee sits under it. A frame function calling a JSPI leaf is allowed, and that is what the chain demo below measures.

```text
[forkable-coro] summary 1 suspendable functions 1 jspi functions
```

`temp/fork-jspi/` holds the minimal case. `coexist.c` has `process_main`, which forks, and `jspi_count`, which sleeps three times. The host calls `jspi_count` before the fork and again after it, so the kernel copies its images in a module that already parked through a suspending import.

```sh
bash temp/fork-jspi/run_coexist.sh
```

```text
[forkable-coro] summary 1 suspendable functions 1 jspi functions
PASS only the fork function became a coroutine
jspi before fork 5
fork parent 12 child 11
jspi after fork 23
PASS frame suspension and JSPI ran in one instance
PASS a function with both mechanisms stops the pass
```

The three checks read the module, not just the output. `process_main.coro` exists with a `coro.begin` frame, the `jspi_count` body has no `coro.*` intrinsic at all and still calls `emscripten_sleep`, and `mixed.c`, which calls both `forkable_suspend` and `emscripten_sleep` in one function, stops `opt` with

```text
forkable: function mixed_mechanisms mixes frame suspension with JSPI, pick one mechanism
```

Node needs `--experimental-wasm-jspi` for this, so the script points at the Node that ships with emsdk rather than the system one.

The Xaw button needs `libXext.a` for `XShapeCombineMask`, and the port links only the archives that exist, so the demo lists `Xaw Xmu Xt Xpm Xext X11` in `LIBS` and the target builds those archives before it links.

`fork-hello` carries both paths in the real demo, and the JSPI side is a real input wait inside the toolkit loop. The window opens through `XtAppInitialize` and holds one Xaw `Command` widget, a 560 by 160 button. After the fork each process calls `em_x11_demo_wait_for_click` in `hello.c`, which runs `XtAppNextEvent` and `XtDispatchEvent` until the button callback runs. `XtAppNextEvent` reaches `XNextEvent` in `native/em_x11/event_queue.c`, which suspends through `emscripten_sleep` while the queue is empty, so the kernel turn that resumed the frame stays inside the park and continues when the click arrives.

The counters prove the wait happened inside each process. They start at 10, add 1 for the child and 2 for the parent, and add 10 for the click the bridge reports, so 22 and 21 mean both processes came back from their own park. The bridge is told which side is asking, and the callback draws that label on the shell, so the picture shows which process ran the action.

```text
glue suspending true promising true
console log: fork-hello: parent 22 child 21
drawn text
press me
child action
press me
parent action
parent exit 22   child exit 21
PASS both processes ran the button action inside their own kernel turn
```

The check dispatches two `Input.dispatchMouseEvent` clicks over the DevTools protocol at 200,150 and 340,190, both inside the button. One process drew the child label and the other drew the parent label, so the action ran in the process that dispatched the event, and the exit codes stayed 22 and 21. The repeated `press me` lines are the widget redrawing its own label on press and release. Nothing in `hello.c` calls `emscripten_sleep` itself any more, the park is reached through `XNextEvent`, and the pass module still holds no JSPI call of its own, which `grep -c emscripten_sleep transformed.bc` confirms with zero.

One detail costs a rebuild to find. A window that selects `ExposureMask` receives an expose event before any click, so the first `XNextEvent` returns immediately and the demo runs to completion without waiting. The bridge loops until it sees a `ButtonPress`, which is also what a real toolkit would do.

### One chain

`temp/fork-jspi/chain.c` puts both mechanisms in one call chain instead of two neighbouring calls. `fork_then_jspi` forks and then calls the JSPI leaf, `jspi_then_fork` calls the same leaf and forks once it returns. The leaf is `jspi_pause`, which sleeps once and adds one.

```sh
bash temp/fork-jspi/run_chain.sh
```

```text
[forkable-coro] summary 2 suspendable functions 1 jspi functions
PASS both chain functions kept a frame and their JSPI call
PASS the JSPI leaf stayed a plain suspending function
fork then jspi parent 13 child 12
jspi then fork parent 25 child 24
PASS a fork and a JSPI park ran in one chain in both orders
PASS a JSPI function over a suspendable callee stops the pass
```

The numbers come from the counters. The first chain starts at 10, the JSPI leaf adds one, and the client adds 1 for the child and 2 for the parent, so 12 and 13. The second starts at 20, the leaf makes 21, and the client adds 3 for the child and 4 for the parent, so 24 and 25. Both chains run two kernel runs in one instance, which the kernel allows because `microkernel_run` resets the process table and the pid counter.

The reversed shape is a stop rather than a transform. `reverse.c` has a JSPI caller over a suspendable leaf, and the pass reports

```text
forkable: function jspi_caller is a JSPI function that would need a copied frame
```

The limit is still interleaving inside one activation. A JSPI park from inside a frame function suspends the whole kernel turn and resumes it later, so nothing else in that turn runs while it is pending, and a fork cannot be requested from a frame that is already parked under JSPI. Two independent JSPI channels do overlap, which the next section measures. What they cannot do is share a stack budget or module state without one channel writing over the other.

## Two JSPI channels in one instance

Stock Emscripten wraps a fixed set of exports once, at instantiation, and keeps one `Asyncify` object with one `asyncExports` set. That does not stop a second activation from starting while the first is parked. `WebAssembly.promising` is stateless per call, so a host that keeps the raw export can put its own wrapper on it and run two channels side by side.

`temp/jspi-two-runtime/` holds the probe. The scripts stay untracked in the sandbox, so the paths name the working copy that produced the numbers below. `channels.c` gives every channel a frame with a filled 4 KiB local array and a recursive chain, parks through `emscripten_sleep`, and checks its own words after the wake. A module counter records how many channels were parked at once. The host puts two separate `WebAssembly.promising` wrappers on the raw `channel_run` export and calls both.

```sh
bash temp/jspi-two-runtime/run_two_channels.sh
```

```text
PASS both wrappers returned a Promise
PASS channel 1 resolved with its own value
PASS channel 2 resolved with its own value
PASS the two channels kept separate frames
PASS the two deep chains kept separate frames
PASS two channels were parked at the same time
PASS both channels completed
```

The two calls resolve with `1030` and `2030`, the peak is `2`, and every level of both frames reads back `bad=0`. The frames sit at `0xfd40` and `0x9ce0` and the deepest frames at `44256` and `19584`, so the two regions do not overlap while both are parked. Two activations of the export that stock Emscripten wrapped itself behave the same way, `3020` and `4020` with peak `2`.

The budget is shared. With the default 64 KiB stack, two channels at 32768 bytes each pass and 36864 bytes each stop with `RuntimeError: memory access out of bounds`, so the first depth that does not fit is 7. A depth 8 run passes once `-sSTACK_SIZE=262144` is set, and eight channels at 12288 bytes each pass at 1 MiB with peak `8`, values `1010` to `8010` and adjacent frames `0x3060` bytes apart. The budget is therefore the channel count times the deepest use of one channel, not a per channel limit.

Module state does not follow the channel. A global `context_owner` written by each channel before the park reads back as the other channel after the wake, which is the Cloudflare and Tokio thread-local observation in C form. A per channel runtime context has to be swapped at every park and wake, because a wasm global and a thread local are per instance.

The wrapper set is static. A raw export that parks without a `WebAssembly.promising` wrapper throws

```text
SuspendError: trying to suspend without WebAssembly.promising
```

and `-sJSPI_EXPORTS` matches the wasm export name, so `channel_auto` wraps and `_channel_auto` silently does not, with the same throw at the first park.

An exit belongs to the instance, not to the activation. `emscripten_force_exit(7)` inside one channel rejects that channel's promise with `ExitStatus {name=ExitStatus message=Program terminated with exit(7) status=7}` and leaves a second parked channel to resume and resolve `5010`. With `-sEXIT_RUNTIME=1` node records `process.exitCode = 7` and ends the process after the event loop drains, and the parked channel still completes.

The frames are not protected. A channel that wakes and then recurses deeper than it did before allocates from the shared stack pointer and writes over a channel that entered later. In `temp/jspi-two-runtime/overrun.c` channel 1 parks at `sp=56016`, channel 2 enters and parks at `sp=35024`, and channel 1 wakes with `sp=35024`, so the pointer did not return to the value it had at its own park. The second recursion of channel 1 then lands at `0x5830` through the five parked frames of channel 2 at `0x8930` to `0xcab0`, and channel 2 reads 1016 changed words per frame, 5080 in total. The control run, where channel 1 does not recurse past its own frame after the wake, reads `bad=0`.

The limit of this measurement is the node runtime. Eight channels were the most parked at once, the browser runtime was not tested, and the fork kernel was not part of the probe.

## waitpid and reaping

The standard `wait` and `waitpid` from `<sys/wait.h>` are the entry points the pass lowers, so a program uses them without any hand written declaration. `wait(status)` becomes a request with target minus one and no flags, `waitpid(pid, &status, options)` becomes a request with its three arguments, and `microkernel_waitpid` stays for callers that want to name the primitive directly. All three share one protocol. The pass replaces the call with a request that carries the target pid and the status pointer, a suspend, and a resume that reads the reaped pid from the kernel and then lets the kernel store the status through the pointer. The status follows the POSIX packing, so the exit code sits in bits 8 to 15 and `(status >> 8) & 0xff` reads it back.

The wait state lives in the process entry, not in the kernel as a whole. Each process carries its own target, options, result and status value, so two processes can wait at the same time and neither overwrites the other. After the resume returns, the turn looks for a child of the current process that already exited and matches the target, and if it finds one it records the pid, recycles that slot back to free, and queues the current process again. If children exist but none has exited, `WNOHANG` reports zero and returns, while a blocking wait turns the process blocked and leaves the queue. When a process exits it wakes a blocked parent, and the wake itself performs the reap. With no children at all the wait returns minus one instead of blocking.

```sh
bash temp/fork-wait/run_wait.sh
bash temp/fork-wait/run_waitlibc.sh
```

```text
PASS every waiting function kept a frame and a wait request
wait first parent 25 reaped -1 blocked 1
child first parent 26 reaped -1 blocked 0
two children parent 197 reaped -1 -1 blocked 1
parallel parents parent 1254
nohang then block parent 126
slot reuse parent 1198
PASS waitpid blocked, woke, reaped and recycled the slots
```

The libc path is checked separately, with a program that includes `<sys/wait.h>` and calls the standard functions.

```text
PASS the libc wait calls became kernel wait requests
libc wait parent 102
libc waitpid parent 105
libc nohang parent 126
PASS wait and waitpid reached the kernel and reaped the status
```

`wait(NULL)` reaps the child and gets its pid back, which the parent packs as 102. The blocking `waitpid(pid, &status, 0)` returns the pid it was asked for and status 5, packed as 105. `waitpid(pid, &status, WNOHANG)` reports zero while the child is parked and the following blocking call reaps status 6, packed as 126. The script also fails if any `call i32 @waitpid(` or `call i32 @wait(` survives the pass, so the numbers cannot come from libc.

The three orders are the three cases a wait has to handle. In the first the child parks three times on a frame marker, so the parent reaches the wait while the child is alive and has to block, and the child exit wakes it. In the second the child returns at once, so the parent reaps a zombie on its first try and never blocks, which the blocked counter shows as zero. In the third the parent forks twice and waits for the second child first, which blocks, then for the first child, which is already a zombie. The parent exit of 197 packs both statuses, 7 and 9, plus 100 for both reaps returning the pid that was asked for. The reaped lines are minus one because the slots were recycled and nothing answers for those pids afterwards.

Three more cases cover the rest. In `parallel_parents` the tree has two parents under one root, each with its own child, and both parents block at the same time before either child exits. Each parent reads the status of its own child and the root returns 1254, which only comes out right when the two waits keep separate state. In `nohang_then_block` the first call passes `WNOHANG` while the child is still parked and reports zero without blocking, and the second call on the same pid blocks and then reaps status 6, which the parent packs as 126. In `slot_reuse` the first child is reaped, a second fork takes the freed slot under a new pid, and the old pid answers minus one afterwards, which the parent packs as 1198.

One bug came out of the ordering. The first version wrote the status through the parent's pointer at wake time, but the wake runs under the child's turn, so the active image was the child's and the write landed in the wrong process. The kernel now records the status value and hands it to the parent at resume time, when the parent image is active again.

## execve by replacing the image

The marker is `microkernel_execve(entry)`. The pass lowers it the same way as a fork or a wait, with a request that carries the new entry point, a suspend, and a resume switch. The kernel keeps one pristine copy of the state that exists before any frame runs, and `microkernel_init` takes that copy, the shadow image, the private regions and the static span. When a turn sees an exec request it copies the pristine shadow image back over the active one, restores the pristine private regions and the pristine static span, calls the entry point to build a fresh root frame at the new image top, resets the depth to one, saves the image and queues the same process again. The old frame tree is unreachable after the copy because the frame registry lives in the image header that the pristine copy resets. The parent needs nothing special. Its own image is loaded at the start of its next turn, so it never sees the restore.

The process keeps its slot and its pid across the exec, which is what the real call does. The pass replaces any use of the call result with minus one because the child frame that called `microkernel_execve` never resumes. The resume case for zero is still emitted so the coroutine switch stays well formed.

Both programs are linked into one module, so this is image replacement rather than loading a new binary. That was the first path in the plan and it held, so the fallback of a second wasm instance was not needed this round. The demo dirties a counter before the fork, the child execs into a program that adds seven to the same counter, and the parent reports its own counter in the hundreds digit and the child exit code in the tens and units.

```sh
bash temp/fork-exec/run_exec.sh
```

```text
PASS both programs kept a frame
PASS the child exec and the parent fork both use a kernel request
PASS the counter is part of the per-process image
exec parent 1327 execs 1
PASS the child ran the replacement program on a fresh image and the parent kept its own
exec parent 1375 execs 1
PASS an exec without a pristine copy was rejected instead of running on the old image
```

The pristine counter is zero, the parent writes eleven, the replacement program adds seven and exits 207, and the parent reports 11 * 100 + 2 * 10 + 207 = 1327. The digit 11 on the parent side is the proof that the parent kept its own data segment. The execution count is one, so the request fired once.

The first version printed 238 and the child exit was 218, which means the replacement program started with the parent counter of eleven. Two things were wrong and both are about what the pristine copy covers. `build_static_gaps` ran only from `microkernel_run`, which happens after the root ramp has already run, so `save_libc_state` in `microkernel_init` returned early because the kernel was still in descriptor mode and the static snapshot was empty. The private region table had no pristine slot at all, so the child's counter could only come from its fork copy. The fix builds the gaps in the init call as well, gives the private arrays a ninth slot, and saves and loads the private regions with the pristine slot. With that in place the child sees the initial value and the parent keeps eleven.

The second case builds the same program without the init call. There is no pristine copy, so the kernel refuses the exec, the child exits minus one, and the parent reads status byte 255 and reports 1375. A refused exec is visible to the parent instead of silently running the new program on the old image.

The limits are the ones a single module implies. Only programs already linked into the module can be exec'd, with no path lookup and no loader. The entry takes one integer, so there is no argument vector or environment. The heap is not truncated because the pristine arena snapshot has size zero, so a replaced program starts with the previous break. The data segment is only as private as the region table, so a global that the pass does not list stays shared with the parent. A real exec needs a second module instance or a second memory, which is the next decision.

## execve across two instances

The image swap only reaches programs that are linked into the same module. The second path gives the new program a module of its own, selected by a path. The marker is `microkernel_execve_path(path, argv, envp)`. The pass lowers it like the other exec form, with a request, a suspend and an exit case. The request carries the three pointers, and the kernel copies the strings into its own buffers while the calling image is active, because a pointer from the first instance means nothing in another instance.

The kernel does not touch its image on this path. It records the path and the strings, parks the calling process in the exec state and stops the turn loop with run status 2. The host reads the strings through the kernel getters, looks the path up in its module table, starts that module and runs its program. The second module is built with the same kernel and the same pass and is entered through `em_x11_child_main`. Its memory is its own, so the program starts from its own initial data with no restore step at all. Before the program runs, the host writes one block into the new instance that holds the path, the argument strings, an empty string, the environment strings and another empty string. `microkernel_parse_arguments` turns that block into `microkernel_start_path`, `microkernel_start_argc`, `microkernel_start_argv`, `microkernel_start_envc` and `microkernel_start_envp`, and the program reads them like any other global. When the program returns, the host passes the exit code to `microkernel_complete_exec`, which marks the parked process exited and wakes a blocked parent. `microkernel_resume` then continues the loop from the existing queue instead of re-initializing the process table.

What crosses between the instances is the path, the argument vector, the environment vector and the exit code. The JavaScript host is the loader and owns the path to module map. It instantiates the second module only when the request arrives. The kernel caps a request at 128 bytes of path, 1024 bytes of strings, 8 arguments and 8 environment entries. A request that does not fit is refused in the turn before the host is asked to start anything, so the child exits minus one and the parent sees a status instead of a partial start.

```sh
bash temp/fork-instance/run_instance.sh
```

```text
PASS the child asked for a path, an argument vector and an environment
PASS the second module is a plain program with its own frame
exec path parent 1351 child 231 program /bin/prog_b args prog_b,alpha env MODE=test
PASS the program read its path, arguments and environment from the new instance
```

The child builds its exit code from its start state. The path is 11 bytes, the arguments are 6 and 5 bytes, the environment is 9 bytes, so the score is 31 and the program exits 231. The parent reports 11 * 100 + 2 * 10 + 231 = 1351, with its own counter in the hundreds digit as before. The host also asserts that the two `HEAPU8` buffers are different, so the start block cannot have leaked through shared memory.

The first build of the second module failed at link time with

```text
wasm-ld: error: child-transformed.o: undefined symbol: microkernel_private_region_count
```

because the pass emitted the region tables only when it saw a fork call, and a module that only runs a program has none. The kernel references both tables unconditionally, so the module could not link. The pass now emits the tables whenever the module defines `microkernel_run`, which covers any module that carries the kernel.

The start state globals produced a second failure. They started as plain globals, so the pass listed them in the private region table and `run_fork_libc.sh` failed with `private regions 6 bytes 24` where it expects one int. The start state belongs to the instance, not to a process, so the five globals moved into the shared section and the table went back to one entry.

The limits are in the host protocol and in the loader. The kernel keeps eight exec slots, but the process table holds eight entries including the script, so seven processes can be out and the eighth fork reports minus one with `EAGAIN`. That is the real ceiling, and the shell demo measures it: seven stages fill the table and every exec slot they take is busy at the same time. The host reads a slot by number and asks `microkernel_exec_slot_used` for every slot, because the last request the kernel reported can already be an older one when a resume that moved bytes also made the parent take another exec. `microkernel_exec_slot_peak` reports the largest number of slots that were in use together. The host has to call `microkernel_complete_exec_slot` and then `microkernel_resume`, and if it never does the parent stays blocked forever. The path map lives in JavaScript and there is no filesystem behind it, no `PATH` search, no shebang and no interpreter. The argument and environment strings are copied through the kernel rather than inherited, so the environment is whatever the parent passed and not the parent runtime state. The caps are fixed sizes in the kernel. The first instance has to stay alive because it holds the process table and the parent frame, so this is not a way to replace the whole instance.

Waiting for a free slot instead of refusing is possible but deadlocks. The request would park in a new state, `complete_exec_slot` would move one waiter back to the queue, and the exec call would have to allocate and stage again when its frame resumes, because the staging buffers are global and a second request would overwrite the first. The host already treats run status 7 as a wait, so it needs no new call. The deadlock is the reason not to do it. Programs can be blocked on a pipe whose only writer is the process waiting for a slot, and then nothing in the instance can move. A refusal fails one command at once and is visible in the exit code. With eight slots the question is closed anyway, because the process table refuses the eighth fork before the slot table can fill. A ninth slot would need a ninth process entry, and one entry costs a 64 KiB image slice, so the process table is the thing to grow if a workload ever needs more.

## libc fork and execve

The standard calls from `<unistd.h>` now reach the kernel. The pass matches `fork` and `execve` by their exact names next to the explicit markers, so a program written for Unix needs no annotation at the call site. `fork()` lowers to the same request, suspend and result read as `microkernel_fork()`, and `execve(path, argv, envp)` lowers to the same three pointer request as `microkernel_execve_path`. The wait entry points already worked this way since the wait round. The markers stay as the low level interface, which the other demos use and which the pass lists in its summary.

The libc definitions of `fork` and `execve` are still in the final module, because the link brings libc in after the pass has run. Nothing calls them once the call sites are rewritten, so they are unused code rather than a second implementation. No Emscripten source is changed and no libc symbol is overridden at link time.

```sh
bash temp/fork-libcexec/run_libcexec.sh
```

```text
PASS libc fork and execve became kernel requests at the call sites
PASS the second module is a plain program with its own frame
exec path parent 1351 child 231 program /bin/prog_b args prog_b,alpha env MODE=test
PASS libc fork returned twice and execve started the second instance
```

The script also fails if any `call i32 @fork()` or `call i32 @execve(` survives the pass, so the numbers cannot come from libc. `fork()` returns twice through the same lowering as the marker, the parent gets pid 2 and the child gets zero. The child `execve` stops its turn and hands control to the host, so the second instance starts the new program and the first instance only continues when the host brings the exit code back. The child builds 231 from its start state and the parent reports 11 * 100 + 2 * 10 + 231 = 1351, which is the same result as the marker demo.

## Pipes and descriptor inheritance

The kernel keeps a descriptor table in each process entry and four pipe objects in shared memory. A pipe carries a 128 byte ring, a count of open read ends and a count of open write ends. `pipe`, `dup2` and `close` become plain kernel calls because they only change the table, and the kernel writes the two new descriptor numbers through the pointer while the calling image is active. Fork copies the table and bumps both reference counts, so both processes hold the same ends and the stream ends only when the last write end closes. Process exit and a completed exec close every descriptor the process holds.

`read` and `write` park the frame instead. The request records the descriptor, the buffer and the byte count, and the turn either moves bytes or blocks the process. A read on an empty pipe blocks while a writer exists and returns zero when the last write end is gone, which is the end of the stream. A write to a full pipe blocks until the reader drains it, and a write can return fewer bytes than asked, so a writer has to loop. A write with no reader left returns minus one instead of raising a signal.

The exec path carries the table across instances. The kernel exports the inherited pipe descriptors with their direction and pipe token, the host attaches the write ends to the second instance as relays, and a write on a relay stops the second instance with run status 3. The host copies the bytes into a staging buffer in the first instance, forwards them into the pipe and resumes the second instance with the accepted count. The pipe itself never leaves the first instance. A relay descriptor is exported too, so a program that execs a program hands the nested one the same pipe. The host gives every instance a token it allocates itself, so the token in a nested descriptor names an endpoint the host already recorded, and the bytes reach the instance that owns the pipe no matter how many levels sit between.

```sh
bash temp/fork-pipe/run_pipe.sh
bash temp/fork-pipe-exec/run_pipe_exec.sh
```

```text
PASS pipe, close, read and write became kernel calls
pipe parent 20240
PASS the child blocked on a full pipe and the parent saw 200 bytes then EOF
PASS the pipe descriptors were set up before the exec
PASS the new program writes through a kernel request
pipe exec parent 1127 child 7
PASS the parent read the new program output through the inherited pipe
```

In the first demo the child writes 200 bytes through a 128 byte pipe. The first write takes 128, the second one blocks, and every later write takes what the parent has just drained. The parent reads in 64 byte chunks, so the stream arrives in four reads and the fifth read returns zero after the child closes its end. The packed result 20240 is 200 bytes * 100 + 4 reads * 10 + exit code 200.

In the second demo the child moves the write end to descriptor 1 with `dup2`, closes the original descriptor and execs. The host attaches descriptor 1 as a relay in the second instance, the new program writes `hello pipe\n`, and the parent reads 11 bytes and then zero. The parent returns 11 * 100 + 2 * 10 + 7 = 1127.

The first attempt printed `pipe parent 0`. The pipe was created in the root ramp, before `microkernel_run`, and the run reset the process table, which cleared the descriptor table that `pipe` had just filled. The child then had no pipe, the parent returned minus one and the run drained with exit code zero. The run now saves and restores process zero's table across the reset, and a pipe slot is released when both ends close.

The limits are in the table and in the relay. The kernel holds 16 descriptors per process and eight pipes, each with a 128 byte buffer, so a larger transfer has to loop and several pipes can starve a later one. There is no `pipe2` flag handling and no `F_DUPFD`. A write into a pipe with no reader left raises `SIGPIPE` through the modeled signal table, which is why the private name line that lost its reader died with exit 141 until the descriptor numbers were fixed. A relayed write is accepted once per turn with the bytes that fit, and a turn with no room parks the process on a 16 entry wait queue until the host measures room in the pipe and wakes the oldest waiter for that token. A relayed read that finds the pipe empty and a writer still alive parks on the same queue, and the instance that owns the pipe records the token when a write lands or the last writer closes, so the host wakes the oldest waiter from that record instead of measuring the pipe. Wakeups are per token and in arrival order, so two programs that wait on the same pipe are served in turn instead of racing in the same order every round. Readiness and timeouts on a relayed descriptor are in the next section.

## poll, select and nonblocking descriptors

A descriptor carries a flag word, and `fcntl` with `F_SETFL` or `F_GETFL` changes it through the kernel table. `O_NONBLOCK` turns a read on an empty pipe and a write on a full one into an immediate minus one instead of a parked frame. `poll` and `select` park the frame and re-evaluate on every wake. `poll` rewrites the `revents` word of each entry and `select` clears the bits that are not ready, both in the caller image. A poll on a descriptor whose writers have all closed reports `POLLIN` together with `POLLHUP`, and a select on the same end reports readable, so the following read returns zero. Any pipe change wakes every parked poll or select, because the kernel has no per-descriptor wait list. The element count of a select is capped at the descriptor table size.

A positive timeout has no clock behind it, so it parks the same way a negative one does. A zero timeout returns at once with the count of ready entries, which is what the demo uses to check an empty nonblocking pipe.

A read on a descriptor inherited into the second instance is relayed the other way. The kernel exports the read ends as well as the write ends, the host marks them with `microkernel_attach_relay_read`, and a read stops the second instance with run status 4. The host moves the bytes out of the pipe into the staging buffer in the first instance, copies them into the second image and resumes with the count. A relayed read that finds the pipe empty and still open returns minus one rather than blocking, and the waiter goes on the read queue with the endpoint recorded against the pipe, so the wake reaches the instance that reads even when the owner sits two execs further up.

```sh
bash temp/fork-poll/run_poll.sh
bash temp/fork-relay-read/run_relay_read.sh
```

```text
PASS poll, select and fcntl became kernel calls
poll parent 12511
PASS the parent saw data and the end of the stream through poll and select
PASS the read end was set up and inherited before the exec
PASS the new program reads through a kernel request
relay parent 251 child 51
PASS the second instance read the pipe through a relay
```

In the first demo the program checks an empty nonblocking pipe, then forks a producer and a filter chained by a pipe. The producer writes five bytes, the filter upper cases them, and the parent polls the result pipe for data, reads five bytes, selects for the end of the stream and reads zero. The result 12511 is one probe * 10000 + two reaped children * 1000 + five bytes * 100 + the end of stream * 10 + one ready poll.

In the second demo the parent writes five bytes, closes the write end before the fork, and the child moves the read end to descriptor 0 and execs. The new program reads the relayed descriptor, gets five bytes, reads again and gets zero because no writer is left. It returns 5 * 10 + 1 = 51 and the parent returns 2 * 100 + 51 = 251.


## Child frames created inside a resume

A call to a suspendable function is lowered to a child frame that the kernel schedules. The frame is created during the caller resume, and a callee that parks on a descriptor request during that same resume creates it while the process entry already holds the request. The push used to happen after the descriptor and wait checks, so the kernel completed the write, queued the process again and resumed the caller, which read a child promise that had never run. The child then exited zero without running the helper. The push now happens directly after the resume and before anything else in the turn, so the helper runs on its own turn and the caller continues only once the result is written.

Ready-made guard for the case.

```sh
bash temp/fork-helper-return/run_child_result.sh
```

```text
helper parent 443
chain parent 40100
```

The first case forks once and the child returns a helper that writes three bytes and returns 123, so the parent returns 3 * 100 + 2 * 10 + 123 = 443. The second forks twice and both children return their helper, which packs into two reaped children, 200 and 105. Both cases exited zero before the fix.

## pipe2 and SIGPIPE

`pipe2` passes its open flags to the same pair creation, and `O_NONBLOCK` lands on both ends. A write into a pipe with no reader checks the reader count before the free space, so a broken pipe reports the default action even when the buffer has room. With the default handler the kernel ends the writer with 141, the shell convention of 128 plus the signal number. With any other handler the write returns minus one and the process continues. The handler setting lives in the process entry, so a forked child inherits it and an exec resets it.

```sh
bash temp/fork-sigpipe/run_sigpipe.sh
```

```text
sigpipe parent 134107
```

134107 is one probe * 100000 + two reaped children * 10000 + 141 * 100 + 7. The probe reads an empty nonblocking pair and writes two bytes into it. The two children write into a pipe whose read end was closed before the fork, one with the default handler and one that ignores the signal.

At this point only SIGPIPE is modelled, an installed handler is never called, `raise` and `kill` are absent, and `pipe2` ignores every flag except `O_NONBLOCK`. The next section lifts the signal limit.

## Signals

The kernel keeps one handler table per process for SIGUSR1, SIGUSR2, SIGPIPE and SIGTERM. The table holds the raw `signal` handler, so 0 is the default action, the Emscripten `SIG_IGN` value `-2` is the ignored form and anything else is a function the kernel calls. The pass rewrites `signal` when the number is a constant in that set, and rewrites `kill` and `raise` into kernel calls with the same signature, so no suspend is needed. A fork copies the table and clears a pending mask, an exec resets the table to the default action.

Delivery happens at a turn of the target, never inside the sender. `kill` records a bit in the target pending mask and makes a blocked target runnable. At the start of the target turn the kernel walks the mask, in number order, and either ends the process with 128 plus the number for the default action, or calls the handler in the target image and then reports minus one from the request the frame was parked on. The same walk runs directly after a resume, so a `raise` or a `kill` to the process that owns the frame lands before the frame returns a value. A parked `read`, `write`, `poll`, `select` or `waitpid` reports minus one, which is the interrupted behaviour a real kernel gives.

`SIGPIPE` now reads the same table. The default action ends the writer with 141 as before, and both the ignored form and an installed handler let the write return minus one. A handler is also queued, so it runs at the next turn of the writer.

```sh
bash temp/fork-signals/run_signals.sh
```

```text
signals parent 2430341
```

2430341 is one parent handler hit * 1000000 + 143 * 10000 + 3 * 100 + 41. Three children block on a read of their own pipe. The first dies from the default SIGTERM action, so its status byte is 143. The second ignores SIGTERM and raises it itself, then reads one byte and exits 3. The third installs a handler for SIGUSR1, the parent sends the signal, the handler runs and the read returns minus one, so it exits 40 + 1. Before it returns it sends SIGUSR2 to the parent, whose wait returns minus one once and then reaps the child on the retry.

## Close on exec

`O_CLOEXEC` is carried per descriptor. `pipe2` sets it on both ends, `fcntl` supports `F_GETFD` and `F_SETFD` with `FD_CLOEXEC`, `dup2` clears it on the new descriptor and `close` clears it with the slot. An exec closes every flagged descriptor before anything else, on both the image swap path and the second instance path. The export to the host runs after the walk, so a flagged end is not handed to the new instance and its reference count is dropped, which lets the other end of the pipe reach the end of the stream.

```sh
bash temp/fork-cloexec/run_cloexec.sh
```

```text
cloexec parent 1127 execfds 1 child 7
```

The child holds three pipes. The first pair comes from `pipe2` with `O_CLOEXEC`, the second pair gets `FD_CLOEXEC` through `fcntl`, and the third pair stays open. The child duplicates the plain write end to descriptor 1 and execs, so the export holds one descriptor, the parent reads the 11 byte message, gets the end of the stream and reaps exit code 7. The new program also writes to descriptor 6, the flagged write end, and gets minus one because the descriptor is no longer there.

## EINTR and signal masks

An interrupted request now reports the failure a real kernel reports. The kernel writes the errno value through the weak `__errno_location` hook while the target image is active, then saves the image, so the value survives the switch. Emscripten does not use the Linux numbers. Its `bits/errno.h` maps `EINTR` to the WASI value 27 and `EPIPE` to 64, and the first build returned the wrong code because the kernel used 4 and 32. A wait that is interrupted or returns without a child leaves the caller status variable alone, so the pass only writes it when the result is a pid.

`sigaction` and `sigprocmask` are lowered the same way as `signal`. The kernel reads the action and the set with the compiler layout, keeps the handler, the handler mask and the process mask in the process entry, and shifts the set bits because a `sigset_t` numbers its bits from one. A masked signal stays in the pending mask and is delivered once `sigprocmask` lifts the block. While a handler runs, its own signal and the `sa_mask` from the action are blocked, and the previous mask is restored afterwards. An exec resets the handler table and keeps the mask.

```sh
bash temp/fork-signal-mask/run_mask.sh
```

```text
mask parent 111115
```

The parent installs a SIGUSR1 handler, blocks the signal, forks, and the child sends SIGUSR1 and writes one byte. The first read takes the byte without a handler call because the signal is masked. The parent unblocks the signal, reads again, and the pending signal is delivered at the turn, so the handler runs and the read reports minus one with `EINTR`. 111115 is the five probes and the child exit code 5 in one number.

## A signal into the second instance

A pid that exec'd out of this instance has no live slot in the process table, so `kill` cannot deliver to it directly. The kernel records the target and the number and stops the run with status 5 instead. The host reads the pair with `microkernel_remote_signal_pid` and `microkernel_remote_signal_number`, calls `microkernel_deliver_signal` in the module that runs the new program, and resumes that module. The delivery lands on the target turn, where the handler runs and a host request the process is parked on reports minus one with `EINTR`.

The demo runs the two instances in turns. The new program writes a readiness byte, the host carries it into the parent pipe, and the parent reads it and sends SIGUSR1. The new program answers through the same relay, and the parent reaps it.

```sh
bash temp/fork-signal-instance/run_signal_instance.sh
```

```text
signal instance parent 111063 child 43
```

111063 is the two byte counts, the answer byte and the child status, and the child status 43 is 40 plus two for `EINTR` plus one handler call. The host maps the exec'd pid to pid 1 of the second instance, because each instance numbers its own processes from one.

## SA_RESTART and sigsuspend

`sigaction` now keeps the action flags. When a handler that carries `SA_RESTART` interrupts a parked `read`, `write`, `poll`, `select` or `waitpid`, the kernel leaves the request in place instead of failing it, so the next turn reissues it against the current descriptor or child state. A turn that delivers several signals restarts only when every handler in that turn carries the flag. `sigsuspend` never restarts, whatever its handler says.

`sigsuspend` is lowered like `read`, with a request, a suspend and a result. The request keeps the caller mask and installs the one from the argument. The turn parks the process as blocked and nothing but a signal makes it runnable. The delivery runs the handler under the sigsuspend mask, then restores the mask from before the call and reports minus one with `EINTR`.

```sh
bash temp/fork-restart/run_restart.sh
bash temp/fork-sigsuspend/run_suspend.sh
```

```text
restart parent 11111
suspend parent 11123
```

The first demo forks twice. One child sends SIGUSR1, whose handler carries `SA_RESTART`, and writes a byte, so the parent read returns the byte. The other child sends SIGUSR2 to a handler without the flag, so the same read returns minus one with `EINTR`. The second demo blocks SIGUSR1, lets the child send it, and calls `sigsuspend` with an empty mask. The handler runs, the call fails with `EINTR`, and the mask from before the call is back.

## SIGCHLD pending

A child exit records `SIGCHLD` in the parent pending mask when the parent has a handler installed, and also when the parent blocks the signal with the default action. The mask the parent set with `sigprocmask` decides when that bit becomes a handler call. With `SIGCHLD` blocked the exit leaves the bit in the pending mask, and the parent reads it with `sigpending` after `waitpid` has already returned the pid and the status. The handler runs on the turn after the caller restores the mask. Two exits before the mask is lifted leave one bit, because a standard signal is not queued, so the handler runs once.

`sigpending` is lowered like `sigprocmask`, with the same signature and no suspend. The kernel writes the pending mask through the caller set while that image is active, so the value survives the process switch. The ignored form discards `SIGCHLD` at the exit, which is what Linux does, and a default action with an unblocked signal discards the bit at the delivery point. A blocked signal with the default action stays pending, so a parent without a handler can take it with `sigwait`. A delivery takes the bit out of the mask before the handler runs, so a handler that calls `sigpending` sees only the signals that arrived during its own run.

```sh
bash temp/fork-accept/run_accept.sh
```

```text
accept sigchld pending run 0 install 1 block 1 masked 1 child 2 code 52 child2 3 code2 53 pending 0 member 1 early 0 later 1 number 17 unblock 1
```

The parent installs the handler, blocks `SIGCHLD`, and restores the mask from before the block at the end. Two children leave through `exit`, the two waits return pid 2 and pid 3 with codes 52 and 53, and `sigpending` reports the bit. `masked` is a read back of the process mask through `sigprocmask(0, 0, ...)`, so it shows the block is in place. The handler has not run while the mask holds the signal, so `early` is 0. The mask restore makes it run once with number 17, so `later` is 1. `pending 0` is the result of the call itself, `member 1` is `sigismember` on the filled set, and `unblock 1` is the mask restore.

## sigwait and sigwaitinfo

`sigwait` and `sigwaitinfo` block until one of the signals in the set is pending, take that signal out of the pending mask and return it to the caller instead of running a handler. The pass lowers both names into `microkernel_request_sigwait` followed by a suspend, and the kernel resolves the request before the frame resumes. The set, the two output pointers and a flag that names the call live in the process entry. The lowest pending number in the set wins, which is the choice a real kernel makes. `sigwait` reports zero and stores the number through the second argument, `sigwaitinfo` reports the number and fills a `siginfo_t` with `si_signo`, `si_code`, `si_pid` and `si_status`. The caller blocks the signals it asks about, the requirement POSIX states, so the delivery point does not take the bit first.

A parent without a `SIGCHLD` handler now sees the bit. The earlier kernel recorded `SIGCHLD` only when a handler was installed, so a parent that blocked the signal and called `sigwait` would have waited forever. `notify_child_exit` records the bit whenever the signal can stay pending, which covers an installed handler and a blocked signal with the default action. A default action with an unblocked signal still drops the bit at the delivery point, so a parent without a mask behaves as it did and pays no extra turn. The record keeps the sender pid and the wait status, so `sigwaitinfo` can fill the structure. A child that ends through the default action records `CLD_KILLED` with the signal number instead of `CLD_EXITED`.

A child that ends by returning from its top frame raises `SIGCHLD` as well now. That path used to wake a waiting parent and nothing else, so a probe whose child returned instead of calling `exit` left no pending bit. Both paths share `notify_child_exit`.

The focused probe blocks `SIGUSR1` and `SIGCHLD`, installs a `SIGUSR1` handler and forks a child that sends `SIGUSR1` to pid 1 and leaves with code 60.

```sh
bash temp/fork-sigwait/run_sigwait.sh
```

```text
sigwait parent 0 child 2 number 10 pending 0 hits 0
sigwait info 17 signo 17 source 2 code 1 status 60
sigwait reaped 2 code 60
sigwait result 7
```

`number 10` is `SIGUSR1` stored by `sigwait`, `pending 0` is `sigismember` after the call, so the bit is gone, and `hits 0` shows the installed handler never ran. `info 17 signo 17 source 2 code 1 status 60` is `sigwaitinfo` on the child exit, with pid 2, `CLD_EXITED` and the code the child returned. The last line packs the first take, the siginfo fields and the wait into bits 1, 2 and 4, so a run that loses one part reports a smaller number.

The acceptance entry adds a case with no handler at all. The parent blocks `SIGCHLD`, forks two children that leave with codes 54 and 55, and takes them with `sigwait` and `sigwaitinfo`.

```text
accept sigwait run 0 block 1 masked 1 before 0 wait 0 number 17 after 0 child 2 code 54 info 17 signo 17 source 3 sourcecode 1 sourcestatus 55 child2 3 code2 55 unblock 1
```

`before 0` is the pending state read before the first fork, and `after 0` shows the take cleared the bit. `source 3` is the pid `sigwaitinfo` reports for the second child, with `CLD_EXITED` and status 55. Both waits still reap, because the signal is taken from the pending mask and the zombie stays in the table until `waitpid` asks for it.

Two limits remain. The provenance is one record per signal number, not a queue, so a second signal of the same number before the take replaces the sender and the status, which matches the way a standard signal collapses into one pending bit. `sigtimedwait` and the `SA_SIGINFO` handler form are not modelled, so a handler still receives the number alone. Both arrived in later rounds, `sigtimedwait` in r14 and the three argument handler in r16.

## sigtimedwait and a queue of pending instances

The pending state is a queue of instances now, not one record per signal number. Each instance carries the number, the sender pid, the `si_code` and the `si_status`, and `sigpending` reports the queue folded into one mask. A standard number keeps one instance while it is queued, which is the rule a single bit already carried, and a real time number appends every instance it was sent with. `sigwait` picks the lowest pending number in its set and takes the instance that arrived first for that number. `sigwaitinfo` and `sigtimedwait` fill `siginfo_t` from that same instance, so `si_pid`, `si_code` and `si_status` belong to the delivery that was taken rather than to the last one recorded.

`sigtimedwait` shares the request with the other two calls. The request carries the timeout pointer and a kind that names the call. A null timeout waits the way `sigwait` does, a zero timeout checks the queue once and reports minus one with `EAGAIN`, and a positive timeout records a deadline. The deadline is read from the libc monotonic clock, and the conversion from the caller timeout object sits in the same helper layer that poll and select use now. Each of the three calls parks its frame and is resolved by a turn, so the same `EINTR` and `SA_RESTART` rules apply.

The clock work changed poll and select as well. A positive timeout there used to park without a limit, because the kernel had no clock. Both now record a deadline through the same fields and the same conversion, and a poll or select that passes its limit returns zero events. The poll and select probes in this tree were ready before their limit, so the suite does not distinguish the two behaviours.

The deadline needs one turn that nothing else can supply, so a run whose only live process waits on a limit spins until the limit passes. The spin takes a host answer on every pass, so a wake still wins over the clock, and it only happens when no process is runnable. A bare bitcode probe links without libc and has no clock symbol, so its deadlines never pass and the call parks as before. Every module emcc links has the symbol.

```sh
bash temp/fork-accept/run_accept.sh
bash temp/fork-sigwait/run_sigwait.sh
```

```text
accept sigtimedwait run 0 block 1 masked 1 wait 10 signo 10 source 2 code 0 status 0 child 2 childcode 56 zero -1 zeroerrno 6 short -1 shorterrno 6 elapsed 9 unblock 1
sigwait realtime 35 blocked 1 sent 3 member 1 takes 35 35 35 after 0 empty -1 errno 6
```

The first line is the timed case. The child suspends once before it sends SIGUSR1, so the parent reaches `sigtimedwait` with nothing pending and the null timeout really waits. `wait 10` is the number, `source 2` is the child pid and `code 0` is `SI_USER`. `child 2 childcode 56` is the wait that follows. `zero -1 zeroerrno 6` is the form without a wait and `short -1 shorterrno 6` is the ten millisecond form, whose caller clock measured `elapsed 9`. The second line is the real time part of the focused probe. `SIGRTMIN` is 35 in this libc, three sends stay three takes, the pending bit is clear after the third, and a fourth check with no wait reports `EAGAIN`.

Three limits remain. A handler still receives the number alone, because the `SA_SIGINFO` form and its third argument are not modelled. The queue holds sixteen instances, so a sender that outruns sixteen pending real time signals loses the newest one. Number 64 of a `sigset_t` has no bit in a 64 bit mask, so the highest real time number is refused. The first of the three arrived in r16 and the other two still hold.

## A signal while the second instance runs

The second instance used to receive a remote signal only when the host already held control, because a run only returns at a host request, an exec or the end of the queue. `microkernel_step` runs one turn and then reports status 6, so the host gets control between any two turns, not only at a request. The queue, the process table and the images stay as they are, so the next step continues the same run.

```sh
bash temp/fork-signal-live/run_live.sh
```

```text
signal live parent 111066 child 46 steps 8
```

The new program writes a readiness byte and then spends five turns in a suspend loop. The host forwards the byte, steps once, resumes the parent between two steps, takes the remote signal with status 5, delivers it and keeps stepping. The handler runs while the loop is still in progress, so the child reports 46, which is 40 plus four for the empty start and two for the hit inside the loop. The parent reads the answer byte and reaps the child.

## Partial writes and SA_RESTART

A blocking write now completes the whole buffer across turns instead of returning what fits. The request keeps an offset, so a turn that finds room moves the next part of the buffer and parks again when the pipe fills. A nonblocking write still reports what it moved. An interrupted blocking write without `SA_RESTART` reports the bytes it already moved with `EINTR`, and with the flag the next turn continues from the offset instead of copying the head of the buffer a second time.

```sh
bash temp/fork-restart-offset/run_offset.sh
```

```text
offset parent 1112020
```

The payload is 200 bytes and the pipe holds 128. The reader child takes 64 bytes and sends a signal, which lands while the writer is parked. With `SA_RESTART` the write finishes and returns 200. Without it the write returns the partial count with `EINTR` and a second write moves the rest. Both readers see exactly 200 bytes, so a restart that rewrote from zero would show 328 and fail the run.

## Polling for a remote signal

The step call works but it makes the host drive the second instance turn by turn. A module built with `MICROKERNEL_HOST_POLL` instead keeps an external reference to a poll hook, which a small JavaScript library provides. The kernel calls it at the head of every turn and treats the answer as a pid in the high bits and a signal number in the low byte. The host only installs the callback on the module instance and queues a signal, then resumes the instance once. The kernel picks the signal up between two of its own turns.

```sh
bash temp/fork-signal-poll/run_poll.sh
```

```text
signal poll parent 111066 child 46
```

The output matches the step demo, which shows both paths deliver the signal while the suspend loop is running. A build without the macro calls a stub that returns zero, so the other demos pay nothing and need no JavaScript library.

## A helper that forks inside itself

A suspendable callee becomes a child frame on the shadow stack. The push used to be skipped while a fork was pending, which drops the frame in the one case that matters, a helper whose ramp reaches a fork. The caller then resumed with the frame of a callee that had never run, read the default result and returned zero. The push now happens even with a fork pending, because it only changes the shadow stack and the fork copy later in the same turn carries the frame into the new process.

```sh
bash temp/fork-helper-args/run_helper.sh
```

```text
helper parent 2101
```

The helper takes an int, a pointer to a caller local and a second int, makes a pipe, forks, reads the byte the child writes and reaps it. The parent returns 21 for the helper result times 100 plus the byte count, so a helper whose arguments or frame went missing cannot produce this number.

## A relayed write keeps its offset

A relayed write used to send the whole buffer on every turn and report whatever the host accepted, so a full parent pipe made the next request carry the head of the buffer again. The request keeps its offset now. The turn hands the host the bytes after the offset, the host reports how many it took, and a partial acceptance leaves the request open so the next turn sends only the rest. A host that takes nothing ends the call with the count that did land, which keeps a full pipe from spinning between the two instances.

```sh
bash temp/fork-relay-offset/run_relay_offset.sh
```

A run can also end with every live process parked on something only the host can supply. The status is 7 then, so the host does not read the exit code of a process that has not finished. A relayed write that the host refused parks the process and the host reports room with `microkernel_wake_writer`, which takes the pipe token and returns how many processes woke.

```text
relay offset parent 20200 child 200
relay offset requests 200,200,72
```

The requests show the split and the refused one. The first asks for 200 bytes, the host reports that it took none, and the process parks. The run reports status 7, the host gives the reader a turn, wakes the writer with the token and resumes the instance, which asks for the same 200 bytes again. The parent pipe then takes 128 and the last request carries the remaining 72. The reader child counts 200 bytes and the new program exits with 200, so no byte crossed twice.

## Nested callee frames

One resume can create two child frames. The root calls a helper, and the helper calls a second one before its own first suspend, so the helper frame and the second frame appear in the same resume. The kernel pushed only the frame the root was waiting on, and the next turn resumed the helper while its own child had not run, so the helper continued with the default result of a frame that never started.

The turn now looks at the promise of the frame on top before it resumes anything. A child that is set and not done goes on the shadow stack first, and the caller waits one more turn. The done test is what tells a child that has finished from one that has not, because the slot is cleared by the caller when it resumes, not by the child when it ends.

```sh
bash temp/fork-nested-helper/run_nested.sh
```

```text
nested parent 2101
```

The leaf only suspends, so no fork keeps the caller parked by accident, which is what hid this case in the earlier demos.

The push is not tied to two frames. A chain of four frames puts every pending child on top of the stack before its caller is resumed, and the results travel back one frame at a time.

```sh
bash temp/fork-nested-chain/run_chain.sh
```

```text
chain parent 1501
```

The chain builds the same way when the middle frames never suspend themselves, because the push repeats on each turn until the deepest frame is on top. The run reaches depth four in one resume and the results still arrive in order.

## A relayed read parks and wakes

`microkernel_read_complete` takes a negative count to mean the host had nothing to hand over. A blocking read parks on that answer, and a nonblocking one returns minus one with `EAGAIN`, which is 6 in the WASI set. The host puts bytes into the pipe and calls `microkernel_wake_reader` with the pipe token, which moves every process parked on a relayed read of that pipe.

```sh
bash temp/fork-relay-read-wake/run_read_wake.sh
```

```text
relay read parked 1
relay read parent 55 child 55
```

The demo starts with an empty parent pipe that still has a writer, so the first request comes back as minus one and the run reports status 7. The host then puts the word into the pipe, wakes one reader and resumes the instance, which reads the five bytes and exits 55. The bytes reach the image through the read address the request names, because `read_complete` only saves the image and does not copy anything itself.

## One wake for two writers

`microkernel_wake_writer` walks the process table, so one call with a pipe token moves every process parked on a relayed write of that pipe.

```sh
bash temp/fork-relay-two-writers/run_two_writers.sh
```

```text
relay two parent 40024 child 24 wake 2
```

Both writers write 200 bytes into the same relayed descriptor. The pipe holds 128, so the first writer fills it and parks on its next request, and the second writer parks on its first request. The host holds the reader back until the run reports that everything waits, then drains once and wakes both. The reader counts 400 bytes and the parent reports 24, which needs both writers to have written their full buffer.

## A partial relayed read keeps asking

A blocking relayed read now fills the whole request. The kernel keeps the count it has and asks the host for the bytes that are still missing on the next turn, and only an end of stream or a host answer of minus one ends the call with what has arrived. The request moves the offset the same way a blocking write does, so the bytes already in the image are not overwritten.

```sh
bash temp/fork-relay-read-wake/run_read_wake.sh
```

```text
relay read parked 1
relay read again 3
relay read parent 55 child 55
```

The host puts two bytes in, wakes the reader, and the turn after the partial answer asks for three. The second part completes the word and the program exits 55, so a kernel that dropped the first part, or one that returned it as a short read, would fail the run.

## A wake inside a run

The poll hook from the signal work calls into JavaScript at every turn, so the host can use it for more than a queued signal. The callback runs while the instance is inside a resume, and a wake it sends there moves a parked process during that run.

```sh
bash temp/fork-relay-read-midrun/run_midrun.sh
```

```text
relay midrun polls 4
relay midrun parent 55 child 55
```

The reader parks on an empty relayed descriptor and the parent process in the same instance keeps looping. The host resumes the instance once and nothing else until the run returns. On its third poll the hook puts the word into the pipe and wakes the parked reader, which asks again inside the same run, and the request reaches the host as the return value of that one resume call.

## A nonblocking relayed read

The answer from `microkernel_read_complete` now decides the whole matrix for a relayed descriptor. Minus one on an empty pipe is `EAGAIN` for a nonblocking descriptor and a park for a blocking one. A positive count on a nonblocking descriptor ends the call with that count, so a partial answer is a short read and the request never stays open. A zero count is the end of the stream in both modes, and a blocking read that already has part of the request behind it ends with that part instead of parking.

```sh
bash temp/fork-relay-read-nonblock/run_nonblock.sh
```

```text
relay nonblock parent 15 child 15
```

The program sets the descriptor nonblocking and reads four times. The empty pipe answers minus one twice, with `EAGAIN` both times, and the two good reads return two and three bytes without a single park. The exit code packs the four outcomes as 8 + 4 + 2 + 1, and the run also fails if the instance ever reports the blocked status.

## One poll answer, two effects

The poll hook used to carry only a signal. Its answer is now one number with the signal number in the low byte, the target pid next, then the wake kind and the pipe token, so a single answer can wake a parked process and deliver a signal in the same turn. An answer with the wake bits clear is the old signal only form.

```sh
bash temp/fork-poll-combined/run_combined.sh
```

```text
poll combined polls 3
poll combined parent 160 child 160
```

The reader parks on an empty relayed descriptor and the parent in the same instance loops with a handler installed. The hook answers its second turn with a wake for the reader and a signal for the parent. The handler runs, the reader asks again inside the same run, and the parent returns 160, which needs both effects.

## One answer wakes a reader and a writer

The wake kind in the poll answer is a bitmask now, so one number names readers, writers or both for the same pipe token. A pipe that has a process waiting to read and one waiting to write therefore needs a single answer.

```sh
bash temp/fork-poll-both-wakes/run_both_wakes.sh
```

```text
both wakes parent 24 child 24 polls 15
```

Both ends of one pipe are relayed into the second instance. The reader parks on the empty pipe, the writer fills it and parks on its next request, and one poll answer with both bits set moves the two of them. The parent returns 24, which needs both children reaped and the reader's three bytes. The host must serve the reader before it drains the pipe, or the head of the pipe is gone when the read request arrives.

## A nonblocking relayed write

A nonblocking relayed write now ends with the count that landed, and a request that moved nothing returns minus one with `EAGAIN`. Only a blocking request stays open after a partial answer or parks after a refusal.

```sh
bash temp/fork-relay-write-nonblock/run_nbwrite.sh
```

```text
relay nbwrite parent 12014 child 14
relay nbwrite answers 128,0,0
```

The program sets the descriptor nonblocking and writes 200 bytes three times. The first call fills the parent pipe and returns 128, and the next two find no room and report `EAGAIN`. No request stays open, the process never parks, and the reader in the first instance still sees exactly the 128 bytes that landed.

## Two pipes in one answer

The wake part of the poll answer is now two four bit fields, each a two bit pipe token and two wake bits, so one answer covers two different pipes. A field with its wake bits clear is not used, and an answer that carries only a signal still leaves both fields empty.

```sh
bash temp/fork-poll-two-pipes/run_two_pipes.sh
```

```text
two pipes parent 24 child 24 polls 13
```

The parent hands one read end of two pipes to the new program, on fd 0 and fd 9. Two readers park on two different tokens and one poll answer names both, so a single answer wakes the pair. The parent returns 24, which needs both readers reaped with the byte they expected.

## A nonblocking read with no data at all

The same run now also covers the other end of the range. A nonblocking relayed read that never sees data returns zero at the end of the stream and still never parks.

```sh
bash temp/fork-relay-read-nonblock/run_nonblock.sh
```

```text
relay nonblock parent 31 child 31
```

Five reads: an empty pipe twice with `EAGAIN`, two parts of the word, and a last read that has nothing at all. The exit code packs the five outcomes as 16 + 8 + 4 + 2 + 1.

## Three pipes, and a writer next to readers

The answer carries four four bit fields instead of two, so it can name every pipe of an instance. Each field is still a two bit token and two wake bits, and one field may name a writer of one pipe while another names a reader of a different one.

```sh
bash temp/fork-poll-three-pipes/run_three_pipes.sh
```

```text
three pipes parent 33 child 33 polls 26
```

The new program reads fd 0 and fd 9 from two pipes and writes fd 1 into a third, so three pipes hold a parked process at once. The host refuses every first request, which parks the writer and the two readers, and then answers one turn with a writer field for the first pipe and reader fields for the other two.

A run that ends with every live process parked now asks the host once before it returns, and an answer that moves something lets the run continue inside the same call. Without that the answer could never arrive, because a run with nothing runnable never reaches a turn.

## A wider answer, two signals and eight pipes

The answer is sixty four bits now. The low sixteen bits are a signal number and its target, the next sixteen the same for a second signal, and the top two bytes are a wake mask each, one for readers and one for writers over eight pipes. The pipe count went from four to eight, so a token no longer needs its own field.

```sh
bash temp/fork-poll-two-signals/run_two_signals.sh
```

```text
two signals parent 11 child 11 polls 13
```

The relayed pipe is the fifth one, so its token is four and the old four bit field could not name it. Two processes wait on a signal each, one in a blocking `waitpid` and one in a blocking read. A single answer carries both signals and the reader mask. The parent returns 11 when its handler ran once and the reader exited 60, which needs the reader handler to have run once as well.

Every existing poll demo moved to the new layout. The JavaScript hook returns a `BigInt` because the answer is an `i64`, and a hook that has nothing to report returns `0n`.

## A shell built from the libc calls alone

`temp/fork-shell/` holds a shell built from `fork`, `execve`, `pipe`, `dup2`, `waitpid`, `poll`, `open`, `lseek`, `unlink` and `close`. No file carries a suspend marker, so the pass finds every suspend point from the libc calls alone.

```sh
bash temp/fork-shell/run_shell.sh
```

```text
PASS the script runner and all fourteen programs lowered from libc calls alone
exec slots peak 7
relay waits 5 wakes 5
fourth instance 15
fourth park 1
shell script 1111111111
PASS the shell built every line with fork, execve, pipe, dup2, waitpid, poll, open, lseek and unlink
```

The shell instance does one thing, an `execve` of a path the host maps to the second module. The script runner in that module reads eight lines from a table. The first is `/bin/shout | upper | /bin/suffix`, two programs from the path table around one builtin. The second is `hello | /bin/upper | suffix`, one program between two builtins. The third is `flood | /bin/drain`, where the builtin writes 200 bytes into a pipe that holds 128 and the program reads them back. The fourth is `/bin/big x2 | /bin/sink`, two programs that each write 200 bytes in one call into the same pipe, and a third program that reads 400 before the end of the stream. The fifth is `/bin/spawn`, a program that forks and execs `/bin/inner` from inside its own instance, so the nested request runs in a third instance. The inner program writes `7` on the descriptor its parent inherited, which is a relay of this instance's pipe, and the parent program waits and writes `!` on the same descriptor, so two instances produce the two bytes of the word this script reads. The sixth opens a named file, writes two bytes and hands it to `/bin/filenest`, which execs `/bin/fileleaf`; the leaf appends a byte through a host handle, reads the three bytes back, and this instance reads the same three bytes through its own descriptor. The same leaf opens the name this instance created and the name `/bin/filenest` created, then creates a name of its own and removes it. It then execs `/bin/deep`, which runs in a fourth instance with the same two descriptors, so the chain has one more layer than the others. `/bin/filenest` creates its name before it execs the leaf and stays alive on a gate until the check is done, and a second program at the same depth, `/bin/probe`, opens the name this instance created and fails on the middle program name, while the leaf one level down finds it. The seventh forks seven `/bin/hold` stages so the process table fills, and the eighth is `hello > captured ; upper < captured > uppercased`, two builtins on named files.

The fourth instance exists to test a name that changes in the middle of the chain. `/bin/filenest` opens `shift`, writes two bytes and removes the name, then creates `shifted` with two other bytes, and the descriptor it kept open crosses the two execs as a host handle under descriptor 11. `/bin/deep` reads that descriptor and sees the bytes written before the rename, fails to open `shift`, opens `shifted` two layers up, opens the script name three layers up and the middle name two layers up, and creates a name of its own. It then appends a byte to descriptor 10, which is the file this instance opened, so the script reads four bytes through its own descriptor and the last one proves that a write through a host handle two execs away reached the slot. The deep program reports its mask in two writes on the descriptor chain, the first a single byte and the second a block larger than one pipe, and returns the mask as an exit code. The layer above reads that code through its own wait, so `fourth instance 15` is the code the fourth program returned and not a value the host guessed. Descriptor 12 is a spare pipe the script fills before the fork and never touches again. A child of the deep program writes one block into it, the block meets a full pipe, and the process parks on the relay wait queue. The script reads the report first and drains the spare pipe afterwards, so the wake reaches the writer two execs away. `fourth park 1` is the park count of the deep instance, so the parked writer path is measured and not assumed.

Every stage is forked before the parent waits. The kernel keeps eight exec slots and reports the largest number that were used at the same time, but the process table holds eight entries counting the script, so seven stages can be out and the eighth fork reports minus one. The host keeps one session per instance, walks them in turn and starts every used slot that has no session yet, because a resume that moved bytes can also make the parent take another exec. When a program asks for bytes its input pipe does not have yet, the host runs the parent instance, which is what lets the builtin stage and the program after it overlap on the third line.

A descriptor that crosses an exec keeps its meaning without the two instances sharing memory. The host allocates the token it hands to the kernel, so a nested descriptor names an endpoint the host already recorded, and a named file slot becomes a handle the owner instance resolves. A read or a write on that handle is one host call against the file table of the instance that opened the file, so the leaf and the script read the same bytes. A name does not travel as a handle, because the nested program does not know the name before it runs. `open` and `unlink` park the frame like a read, and the host resolves the name against the caller's own table and then the tables of its ancestors, nearest first, and stops at the first one that has it. A name nobody has and the flags allow creating goes into the caller's own table, so it belongs to that program and to the programs it starts and to nothing else. That is why the middle program name is visible to the leaf and not to the other program at the same depth, and why the name the leaf creates is visible to no program above it.

The relayed writes of the fourth line are the queue. A program that asks the host to append more bytes than the pipe holds gets back the count that fitted, and the rest of the request stays open. When a later turn finds no room at all, the process parks at the tail of a small queue and the host returns to the round loop. The instance that owns the pipe is run from the host, the pipe space is measured, and `microkernel_wake_writer` moves the oldest waiter for that token back to the run queue. The two writers of the fourth line therefore park and wake in turn, and the line only reads 400 when both were served.

The read side uses the same queue, and the wake comes from the instance that owns the pipe instead of from a host measurement. A relayed read that finds the pipe empty and a writer still alive parks at the tail of the queue, and the host registers a waiter against the endpoint and tells the owner to record the token when the pipe turns readable. The owner kernel keeps one bit per pipe for that registration and writes the token into a small outbox when a write lands, when the last writer closes, or when a host write fills the pipe. The host drains the outbox after every turn of the owner, hands the rows back with `microkernel_wake_reader` and stops calling the owner when a waiter is gone. The host no longer reads the byte count or the writer count of a pipe it does not own, so the wake is caused by the write that made the pipe readable and not by a poll that happened to run after it. The fourth line needs both halves of the queue, because `/bin/sink` waits for the writers and then waits again for the end of the stream, and the count line reads `relay waits 5 wakes 5` from those four parks and the fifth park of the spare pipe in the fourth instance. The queue hands the row to one waiter per wake, so two waiters on the same token are served in the order they arrived.

The file probe seeks to the end, writes one byte, seeks back and reads three, then unlinks the name while that descriptor is still open. It fills the table with two more names and checks that a new open finds no slot until the last descriptor closes. The bytes are read back through the open descriptor, and only after the close does the new open succeed. The packed return value is 1111111111, one digit for the nested name work, the relay write queue, the nested file line with the fourth instance below it, the process table limit, the nested exec, the overlapping line, the poll, the first line, the second line and the rest. The nested file digit needs the three report bytes, the leaf mask, the deep chain mask and the first byte of the block the deep program writes, and the fourth instance line is the exit code that the two execs above it passed up.

Three faults held earlier versions at zero.

The kernel reaped a child for a parent that had not asked about it. `wake_waiting_parent` ran on every child exit, and a parent parked on a read of the result pipe passed its state check, so the writer's exit cleared a wait the parent never made and wrote the writer pid into the wait result. The parent then reached `waitpid(writer, ...)`, found no zombie left, blocked on a child that was already gone, and the run ended with a status that says every process waits. The wake reaps only when the parked process is inside a wait request now, so an exit with no matching wait stays in the table as a zombie, the way the real call leaves it.

The forked stage fell through into the next script line. The child branch returned from `run_pipeline`, the copied frame returned to the script runner, and that copy then ran the sequence line and forked a second generation. A stage returns from the top of the program now, which is what a child that finished its command does, and it never reaches the next line.

The kernel queue dropped pushes. It is a plain array with a head and a tail, and the only reset happened when a run drained it completely. A run that always left one process runnable walked the tail to the end of the array, so after 64 turns every push was dropped while the queue held a single entry. Two processes stayed runnable and were never scheduled again, and the run returned the default exit code of a root frame that had not finished. The live entries move to the front when the tail reaches the end now, and a push is only lost when all 64 slots hold a waiting process, which the eight process table cannot produce.

The call shape itself was never the problem. `temp/fork-callee-chain/` isolates it, where a plain C function calls a plain C function that forks and waits, and the root ramp has no suspend before the call.

```sh
bash temp/fork-callee-chain/run_chain.sh
```

```text
PASS the chain lowered from the libc calls alone
chain parent 71
PASS the value travelled back through both plain C callers
```

The value crosses both callers, so a child frame under a caller that never parked for it is handled. The earlier note that blamed the shape of the script runner was wrong.

## What the toy covers

Reproduced without changing Emscripten.

- Explicit suspend annotation in plain C.
- Any number of suspend points in straight line code, loops and branches.
- Multiple returns merged through a phi into one cleanup path.
- Suspension reachability over the direct call graph, with a suspend point at every suspendable call site.
- Frame allocation in linear memory and stock `CoroSplit` lowering.
- Result and done state inside the coroutine promise, with no module globals.
- A driver that walks the frame tree instead of driving each level by hand.
- Link stage pass execution over a merged multi-file program.
- Byte copying a parked frame and resuming both copies.
- A module summary of the suspendable set, with flag words and a metadata node.
- Detection of indirect call sites that may reach a suspendable function, with a strict stop or an explicit bounded fallback.
- A fork primitive with a two process exit protocol, a whole image copy at zero delta, a per process frame registry and nested forks.
- A kernel shadow stack that schedules one frame per turn, so the frame tree stays off the wasm call stack and a fork three frames deep returns twice.
- Per process data segment for every mutable global in the merged bitcode, with the kernel state kept in a shared section.
- Per process libc state, with the static span and the malloc arena copied at every switch, so errno, the rand seed, the allocator cursor and pre-fork blocks are separate.
- A suspend point inside a function that also calls real libc, with the final link through `emcc`.
- A CMake option that runs the pass over a real demo target and keeps the stock `emcc` link in charge.
- A `fork-hello` target built inside the full project, with the real `libX11.a` from the fetched third party sources and the transformed object on the same link line.
- Both fork exit codes visible in the demo window in headless Chrome, asserted from the canvas text rather than from a console log.
- A copied frame path and a JSPI path in one module, with the fork function transformed and the JSPI function untouched, and a build stop when one function asks for both.
- A fork and a JSPI park in one call chain, in both orders, with the process tree and the kernel turn surviving the suspension.
- Two JSPI channels parked in one instance, with separate frames and a separate promise per channel, and a stack budget that counts every parked channel.
- A kernel turn parked inside `XtAppNextEvent` until a synthesized browser click arrived, with both processes resuming their own frames and each running one Xaw button action.
- `waitpid` with a blocked parent, a zombie reaped on the first try, two children reaped by pid, and the slot recycled afterwards.
- Two parents blocked in `waitpid` at once, `WNOHANG` reporting zero without blocking, and a freed slot reused by the next fork.
- The libc `wait` and `waitpid` entry points, lowered by the pass, with `wait(NULL)` and both status forms returning the right pid and status.
- `execve` inside one module, where the child replaces its shadow image, its private regions and the static span with a pristine copy and the parent keeps its own data.
- An exec refused when no pristine copy exists, which the child reports as exit minus one and the parent reads as status byte 255.
- An exec that starts the new program in a second wasm instance, selected by a path, with the parent and its kernel state staying in the first one and the path, the argument vector, the environment vector and the exit code crossing between them.
- The libc `fork` and `execve` entry points, lowered at the call site, with the explicit markers kept as the low level interface.
- Pipes with blocking reads and writes, partial writes, end of stream, and descriptor inheritance across fork and exec, including the write relay into the second instance.
- `poll`, `select` and `O_NONBLOCK` over the descriptor table, a two process pipeline waited on from one parent, and a read on an inherited descriptor inside the second instance.
- A forked child that returns the result of a suspendable helper, including a helper that parks on a descriptor request before it returns.
- `pipe2` with `O_NONBLOCK`, and the SIGPIPE default action and ignored form on a broken pipe.
- `kill`, `raise`, `signal` and `sigaction` for five numbers, with the default action, the ignored form and a handler that the kernel calls in the target image, and an interrupted `waitpid` in the parent.
- `O_CLOEXEC` through `pipe2` and `FD_CLOEXEC` through `fcntl`, with the flagged descriptors closed and dropped from the export at an exec.
- `EINTR` on an interrupted read and an interrupted `waitpid`, with the errno value carried in the saved image.
- `sigaction` with a handler mask, `sigprocmask` block, unblock and set, and a masked signal that waits for the unblock.
- A signal sent to a process that exec'd into the second instance, carried by the host and delivered against the other module's pid table.
- `SA_RESTART` on an interrupted read, next to the same read failing with `EINTR` when the flag is off.
- `sigsuspend` on a pending masked signal, with the mask from before the call restored afterwards.
- A pending `SIGCHLD` that survives a blocked mask, read back with `sigpending` after both children were reaped, with one handler call when the mask is restored.
- A turn by turn step call, so a remote signal reaches the second instance while its own loop is still running.
- A blocking write that completes across turns with an offset, a partial count with `EINTR` when a signal interrupts it, and a restarted write that keeps its offset.
- A host poll hook that the second instance calls at every turn, so a queued remote signal arrives without the host stepping it.
- A four frame chain, where every frame is parked on the one below it when it appears.
- A park and wake path for a relayed write the host refuses, with a run status that says every process is waiting.
- A park and wake path for a relayed read, with a negative count from the host and a token wake.
- One wake call that moves two writers parked on the same relayed pipe.
- A partial relayed read that stays open and asks for the missing bytes.
- A wake sent from the poll hook, so a parked reader continues inside the run that woke it.
- A nonblocking relayed read that returns `EAGAIN` and a short count without parking.
- One poll answer that carries a wake and a signal together.
- One poll answer that wakes a parked reader and a parked writer of the same pipe.
- A nonblocking relayed write that reports a short count and `EAGAIN` without parking.
- One poll answer that names two different pipes, so readers of both wake together.
- A nonblocking relayed read that has no data at all and reports the end of the stream.
- One poll answer that names three pipes, a writer of one and readers of two others.
- A blocked run that asks the host once before it returns, so a wake it already sent continues the run.
- One answer that carries two signals and a wake of the fifth pipe, so it reaches three processes. The token would not fit the two bit field of the earlier layout, so the demo is a direct test of the wider mask.
- A suspendable helper with arguments that forks inside its own body, so the child frame is on the shadow stack before the fork copy.
- A relayed write that keeps its offset, so a parent pipe that takes part of the buffer never receives the head of it twice.
- Two plain C callers above a fork, with no suspend in the root ramp before the call, so the value crosses both frames.
- A shell split over two modules, where the first instance only runs `execve` and the second runs `hello | upper | suffix` and `hello ; upper`, all from `fork`, `pipe`, `dup2`, `poll` and `waitpid` with no marker in either file, and every stage a builtin the forked child runs in place.
- The same shell with stages looked up in a path table. Three stages are programs in their own instances and three are builtins, the host answers an exec from the script runner and from a stage inside it, and the redirected line moves a builtin output to a named file and reads it back.
- A program stage that overlaps the builtin stage before it. The builtin writes 200 bytes into a pipe that holds 128, the program reads and writes them back, and the host runs the parent instance whenever the program asks for a pipe the parent can fill. Neither stage can finish alone, so the line only completes when the two make progress in turn.
- Seven program stages out at once, capped by the process table. The shell forks seven `/bin/hold` stages on one empty input pipe before any of them answers, and each holds its slot while it waits. The eighth fork finds no process entry and reports minus one with `EAGAIN`. The kernel reports a peak of seven, and the parent writes one byte per stage to release them.
- A nested exec, where a program starts a program, with the pipe kept across both levels. `/bin/spawn` forks and execs `/bin/inner` from inside its own instance, so the request takes a slot in the second instance and the host starts a third one. The kernel exports the relay descriptor as well, the host gives the new instance its own token and records the endpoint the token stands for, and the inner program writes `7` straight into the pipe the first program instance holds. The parent program waits, writes `!` on the same descriptor and the script reads both bytes in order.
- A named file reached from two levels down. The script opens `nested`, writes `AB` and execs `/bin/filenest`, which execs `/bin/fileleaf`. The leaf gets the descriptor as a host handle, seeks from the end with the size the slot carried, appends `C`, reads the three bytes back and reports on the inherited relay. The script then reads `ABC` through its own descriptor, so both the write and the read reached the slot that belongs to the first instance.
- A name opened through the chain of ancestors. The leaf opens `named`, which the script created and filled with `xy`, and `middle`, which the middle program created one level up, and reads both. It creates `leafonly` in its own table, writes and reads a byte through it, then removes it with `unlink` and fails to open it again. The script still reads `xy` through its own descriptor after the line, and a program at the middle depth cannot open `middle`.
- A relayed write queue with two waiters. `/bin/big` writes 200 bytes in one call twice into the same pipe, and `/bin/sink` reads 400 before the end of the stream. Both writers find the pipe full, park on the relay queue, and the host wakes them once the reader has measured room. The reader parks the same way on the empty pipe and on the end of the stream, and a fifth park comes from the fourth instance, which writes into a prefilled spare pipe through two execs, so the demo prints `relay waits 5 wakes 5` and both directions of the queue ran on a descriptor that crossed the chain.
- A private name per program. `/bin/filenest` creates `middle`, which lands in its own table because no ancestor has it. The leaf one level down opens it, because the lookup walks the ancestors of the leaf. `/bin/probe`, which the script starts at the same depth as `/bin/filenest`, cannot open it, because a sibling is not an ancestor and the probe's answer byte says so. The name the leaf creates, `leafonly`, is in the leaf's table and no program above it can open it, and the leaf itself can remove it with `unlink`.
- Two program stages out at once. The session host starts every used slot that has no session, and the shell line with two programs starts both before either one answers.
- `lseek` and `unlink` on the same named files. The probe seeks to the end, writes one byte, seeks back and reads three, then unlinks the name while the descriptor is open. It fills the table so a new name cannot take the freed slot, reads the same bytes back through the open descriptor, and gets a slot only after the close.

Not reproduced.

- Parking through an indirect call. A table dispatch cannot stop the caller without knowing the target.
- Suspension through recursive call cycles. Bounded mode drives the back edge instead.
- A fork under `forkable_drive_frame`. The driver path has no kernel to copy the image.
- A fork requested from a frame that is parked under a JSPI suspension. JSPI unwinds the instance stack, so the activation that asked for the fork has no live frame to copy. A second JSPI channel parked in the same instance does not change this, because it is another activation.
- Another kernel turn while a JSPI park inside a resume is still pending. The turn holds the whole instance until the park returns.
- `SA_SIGINFO`, `sigwait`, `sigwaitinfo` and `pthread_sigmask`. A restart reissues the request but does not hide a partial transfer, because a parked request has moved no bytes yet.
- Job control and process groups. A stopped or continued child is not modelled, and `SIGCHLD` is raised only for an exit.
- More than one remote signal in flight between two host calls.
- Input delivery while two processes both wait. The clicks are queued by the host and consumed one per process, so a process cannot tell a late click from an early one.
- Frame relocation descriptors and running a process at a nonzero delta.
- Per process libc state beyond the copied span and arena cap. A large allocation, a file descriptor table or a thread local outside the span still crosses the fork.
- Coordination with JSPI at the boundary, including the rule that one function uses either a copied frame or the engine stack.
- Shapes outside the toy subset, such as return types other than i32, invokes and exception handling.
- Loading a program that is not linked into the module on the image swap path. The second instance path loads another module and takes a path, but the host table is not a filesystem, so there is no symbol table and no dynamic linking.
- An argument vector, an environment and a truncated heap on exec. The entry takes one integer and the break is left where it was.
- A real filesystem behind `open`. The name table lives in the instance and holds four 128 byte files, so there is no directory, no permission check and nothing that survives the instance. An `unlink` drops the name at once and keeps the bytes and the slot alive while any descriptor is open on it, so a read through an open descriptor survives the unlink.
- A `PATH` search, a shebang line and an interpreter. The path is matched exactly against the host table.
- Inheriting the parent environment automatically. The demo passes a hand written vector through the call.
- A start block larger than the kernel caps, which are 128 bytes of path, 1024 bytes of strings, 8 arguments and 8 environment entries.
- More than four execs out at once. The kernel keeps four slots and refuses the fifth request with exit minus one.
- Passing file descriptors, signals or shared memory between the two instances. The kernel state carries the strings and the exit code only.
- A call to `fork` or `execve` through a function pointer. Only direct call sites are rewritten, so a table that holds the libc entry points still reaches the stub.
- `vfork`, `posix_spawn`, `pthread_atfork` handlers and `atexit` ordering across the two instances.
- `F_DUPFD`, `O_CLOEXEC` on `open`, a real timeout, and a signal sent to a process in the second instance.
- A relayed read that has to wait for a writer in the other instance, and a relayed write larger than the free space in the pipe. The host reports minus one instead of blocking.

## Failure points

- Stock Emscripten 5.0.3 has no JSPI lifecycle hooks and its Binaryen 128 has no `--jspi-hooks` pass. The hook protocol exists only in the patched 6.0.10 frontend plus custom Binaryen 132, or in wasm-bindgen's walrus implementation.
- A plugin built against LLVM 23.1.0 release headers does not work with the 23.0.0git clang. With exact commit headers the pass loads and runs, but with the minor release headers it aborts with `LLVM ERROR: out of memory`. The reverse also fails in a quieter way. A plugin built from 23.0.0git headers loads into the 23.1.0 `opt` and its pipeline callback never fires. Header version skew is not survivable in either direction.
- The plugin must also match the C++ runtime of the host binary. The Emscripten clang uses libc++ with ABI namespace `__2`, the release `opt` uses libstdc++. A mismatch crashes inside `free` while registering the callbacks.
- `-fpass-plugin` instruments the compile stage only. A whole-module fork pass needs a custom bitcode link pipeline.
- JSPI cannot duplicate a suspended stack. The engine API is one-shot by design. A fork built on JSPI alone either re-executes the child or copies memory without a live continuation.
- Copying a continuation requires every pointer in the frame to be relocatable or the copy to happen at zero delta. HardwareJS has descriptors for the stronger case but production fork currently relies on zero delta.
- Per-fiber thread locals and runtime contexts must be copied with the continuation. Sharing wasm globals or JS tables between parent and child silently couples the two processes.
- The fork primitive copies the libc static span and the arena up to the current break, but not a larger or later allocation. The arena cap is 1 MiB and a fork past it is refused with `ENOMEM`.
- The libc span starts at the lowest mutable program global. A program whose first mutable global sits in the `.bss` output section would leave libc data below the copy.
- `wasm-ld` fails on any transformed module that calls libc with `undefined symbol: strlen`. The final link has to go through `emcc`, which brings libc in as bitcode after the pass has run.
- The driver path of `forkable_drive_frame` recurses once per tree level, so a deep tree costs wasm stack there. Only the kernel path has a shadow stack.
- The pristine copy for exec has to be taken before the root ramp runs and it has to include the private region table. `build_static_gaps` only ran from `microkernel_run`, so the first init call snapshotted an empty static span and the child inherited the parent counter. A host that skips `microkernel_init` has no pristine copy and every exec is refused.
- A module that carries the kernel but never forks still needs the two region tables, because the kernel references them. The pass used to emit them only on a fork call, so the second instance failed to link with an undefined `microkernel_state_private_regions`. The emission now follows the presence of `microkernel_run`.
- The start state globals belong to the instance, not to a process. As plain globals they landed in the private region table and changed the count that `run_fork_libc.sh` checks, so they now sit in the shared section.
- A descriptor table created in the root ramp is cleared by the process table reset in `microkernel_run`. The first pipe demo returned zero for that reason, and the run now preserves process zero's table across the reset.
- A frame was resumed while its descriptor request was still pending, so the call read the previous result. A blocked read on an empty pipe came back as zero and the pipeline filter treated it as the end of the stream. The turn now resumes a frame only when no request is pending, which costs one extra turn per completion.
- Bytes written into the caller image while a request was handled were lost, because the image was saved before the request ran. The read path, the poll `revents` write, the select bit clearing and the relayed read completion now save the image after they write.
- A forked child that returns the result of a suspendable helper exited zero without running the helper body. The child frame is created during the caller resume, sometimes together with a descriptor request from the callee, and the push used to happen after the descriptor checks. The kernel now pushes a new child frame directly after the resume.
- A write into a pipe with no reader succeeded while the buffer had room, so the default SIGPIPE action never ran. The reader count is now checked before the free space.
- Emscripten defines `SIG_IGN` as `(void (*)(int))-2`, so a kernel that compared the handler against 1 treated the ignored form as the default and called it as a function, which aborted with a table index out of bounds. The kernel compares against -2 now.
- A handler is called by the kernel as a plain function during a turn, so it must not suspend. A handler that calls `read` or `write` is turned into a coroutine by the pass, and the kernel would reach its driver instead of its body. The demo handlers only touch a counter.
- Signal delivery happens at a turn boundary, not at the instruction the frame is parked on, so the handler sees the request state rather than a real trap frame. A handler cannot change the return value of the interrupted call, the kernel always reports minus one.
- A pending bit is cleared by the fork, so a signal that arrives between the copy of the handler table and the first turn of the child is lost. The table itself lives in the process entry, so an installed handler survives the fork and the parent keeps its own copy.
- `SIGCHLD` is recorded only when a handler is installed at the exit. A parent that installs the handler after the child has ended gets no call, and a parent with the default or the ignored form gets no pending bit, which matches Linux. A mask that turns the signal into `SIG_IGN` before the next turn drops the recorded bit without a call.
- A handler runs inside the kernel turn, so a `sigpending` call inside it sees only what arrived after the pending bit was taken, and a second child exit during the handler sets the bit again for the next turn. A standard signal is not queued, so a second exit while the bit is already set adds nothing.
- Emscripten reports WASI errno numbers. `EINTR` is 27 and `EPIPE` is 64, not the Linux 4 and 32, so the first EINTR build reported the old exit code. The constants now follow `wasi/api.h`.
- A `sigset_t` numbers its bits from one, while the kernel pending mask numbers them from zero. The first mask build read bit 9 for SIGUSR1 and wrote bit 10, so the block never applied and the signal was delivered before the first read. The set is shifted by one in both directions now.
- The turn delivery check has to look at the deliverable bits only. A pending signal that stays blocked would otherwise requeue the process on every turn without ever resuming its frame.
- A weak reference to a JavaScript library function is not enough to keep it. The linker dropped the library member and the module never called the hook, even with a forced undefined symbol on the command line. The kernel now compiles two ways, a zero stub by default and an external call under `MICROKERNEL_HOST_POLL`, and the module that needs the hook links the library against a real reference.
- The first restart demo sent the signal before the parent reached its read, because the queue runs the forked child first. Both cases looked the same and the run reported 10111 instead of 11111. One suspend marker at the top of each child branch lets the parent park first.
- A suspendable helper called from a coroutine is created as a child frame, but the push was guarded by the pending fork check. A helper that forked during its own ramp lost its frame, the caller resumed with the default result and the run printed zero. The push is outside that check now.
- A relayed write re-sent the whole buffer on every turn. A parent pipe that took 128 bytes of a 200 byte request made the next request start at the head again, and the reader would have seen those bytes twice. The request keeps an offset and the host gets only the bytes after it.
- Two child frames created during one resume used to lose the inner one. The kernel pushed the frame the root waited on, then resumed it before its own child ran, and the helper returned the default result. The turn now pushes a pending child that is not done before it resumes the frame on top.
- A relayed write that the host took nothing of ended with a zero length write, which a blocking descriptor never returns. The process parks now and the host wakes it with a pipe token, and a run whose processes are all waiting reports a status of its own instead of an exit code.
- A relayed read used to end with whatever the host answered, so an empty pipe read as the end of the stream. The host answers minus one now, which parks a blocking read and gives a nonblocking one `EAGAIN`.
- The first two writer run never parked a writer, because the host drained the pipe between two forwards and every request found room. Holding the reader back until the run reports status 7 makes both writers meet a full pipe, and then one wake moves both.
- A partial relayed read lost the bytes the host had already written, because the request stayed open and nothing saved the image before the next load. The keep open path saves the image now.
- The read address of a relayed read points at the buffer plus the offset, so a host that copies into it lands the second part after the first. The first version copied into the start of the buffer again and the program read the wrong word.
- A child frame created by a callee while its caller is already parked deeper in the tree was outside the earlier round. The four frame chain covers it, and the push needed no new code because it looks at the frame on top, not at its depth.
- The browser check runs headless Chromium with the software renderer. It proves the canvas content, not a visible desktop session, and the demo has no controls to exercise.
- A child exit used to reach a parent parked on a descriptor request, reap the child into a wait the parent never made and wake the process out of its read. The parent then blocked on a wait whose child was already gone and the run ended with every process waiting. The wake now reaps only when the parked process is inside a wait request, and an exit with no matching wait stays a zombie.
- A forked child that runs a stage of a script used to fall through into the next line, because returning from the stage function returned to the copied top level frame. A stage returns from the top of the program now. This is a property of the program, not of the pass, and a real child would have called `_exit`, which the kernel does not model.
- The ready queue only reset when a run drained it, so a long run that always kept one process runnable dropped every push after the tail reached the last slot. Two processes stayed runnable and the run returned the default exit code. The live entries move to the front on the next push now. The demos before the three stage pipeline were short enough or blocked often enough to never reach the end of the array.
- A program whose first call is `read` or `write` lost that request. The root ramp runs before `microkernel_run`, the request sits in the shared process table, and the reset at the start of the call cleared it. The frame then resumed and read the default result. A descriptor table created in the ramp was already kept across the reset, and the pending request is kept the same way now.
- A stage that reads from a builtin stage used to wait for that builtin to finish, because the whole instance was parked for the exec. The host now resumes the parent instance when a program asks for a pipe the parent holds, so the builtin runs while the program waits and the two stages overlap.
- A second exec while the first was still out overwrote the slot the host was using, because the host can run the parent during an exec. The kernel refused the second request for a while. It now keeps eight slots, so a line with several program stages keeps them all out, and the process table refuses the eighth fork before the slot table can fill.
- `lseek` takes a 64 bit offset in Emscripten, while the kernel function first took a 32 bit one. The pass replaced the call without changing its type, `getOrInsertFunction` produced an invalid bitcast, and the module trapped in `.Lforkable_kernel_lseek_bitcast_invalid` at the first resume. The kernel signature and its return value are 64 bit now, which matches the libc declaration.
- A file write at an offset past the end left the gap uninitialised. The write zeroes the gap before it copies, so a seek forward and a write read back as zeros, the way a sparse file does.
- A stage inherits every pipe end the runner holds at the fork, not only the two descriptors it redirects. The extra ends keep their pipes open until the stage exits. The demo still reads whole byte counts and polls hangup on the first pipe after the writer process is gone, but a stage that held a surplus write end would hide the end of the stream from the stage after it.
- A program that a program starts can open and unlink a name, and a name now lives in the table of the program that created it. A name created by a program is visible to the programs it starts and to nothing else, so two programs at the same depth do not see each other's names. The lookup stops at the nearest ancestor that has the name, so a program cannot overrule a name that an ancestor already owns by creating a second one with the same spelling.
- `open` and `unlink` had to become suspend points. They used to be a plain kernel call, which works while the table is local. Once a name can live in another instance, the call has to park the frame and wait for the host, so both are lowered with a request and a result like a read. Every function that opens a file is a coroutine now, which the pass finds from the call alone.
- The first version of the private name line used descriptor six for the file and let the line allocate its pipes below that number. The gate read end landed on six as well, so `dup2(gate, 0)` copied the file slot instead of the gate, the middle program read the file to its end and returned early, and the script then wrote into a gate with no reader and died of `SIGPIPE`, which the shell reported as 141. The leaf reads descriptor ten now, above every pipe the line can allocate.
- The host first treated a parked relayed write as a request that had not been answered, because the run status of the last turn was still the write request. It sent the same bytes again on the next round, so the write never went through the wait queue and the demo printed `relay waits 5 wakes 0`. The host now resumes the instance after it parks the request, which turns the run into a blocked status, and the next round goes through the queue.

- The fourth instance failed in the previous round with two symptoms. A program that started another program reported an exit code of zero, and a second write from the fourth layer through a relayed descriptor or a file handle never reached the owner. Both were measured again with the layer rebuilt on this head, in both shapes, a leaf that execs the deep program in place and a leaf that forks it and waits. Neither symptom reproduced in either shape. The deep program returns 15, its own session records 15, the leaf session records 15, the middle session records 15 and the script reads the same mask from the pipe, so the completion path takes the value of the process behind the exec slot. The write through the file handle two execs up lands in the script slot as well, because the script reads four bytes where the third instance appended three. The endpoint table kept every handle the fourth layer asked for, and the parked writer candidate is measured in the next entry.
- The spare pipe is the test for a relayed write that parks on a full pipe two execs above the writer. The first version gave the leaf a pipe it only inherited, and the deep program wrote a block and then a second block. The run printed `fourth instance 15` and `shell script 1111111111` but `fourth park 0`, because the host resumes the instance that owns the pipe after every relayed write it accepts, so the script drained the first block before the second request reached the host. Prefilling the pipe made the first write park, but the same ordering let the script drain after the report and before the host saw the request, so the park still did not happen. The deep program now forks a child that writes the block, and the child writes one byte to a gate pipe before that write. The parent reads the gate, so the child reaches the write request while the script is still waiting for the report, and the write meets a full pipe every time. The run prints `relay waits 5 wakes 5` and `fourth park 1`.
- The first spare pipe version closed the file descriptor by accident. The script opened the pipe last, so its read end took number 10, the same number the child moved the file descriptor onto. The child closed the read end after the `dup2` and closed the file handle with it, the leaf reported mask 1 instead of 3 and returned before it reached the fourth instance, and the run printed `fourth instance null` and a score of 101111111 with no error line. The spare write end moves to 12 and the pipe ends close before the file descriptor takes 10 now.
- A remote file descriptor learns the file size once, when the slot is exported, and only its own writes move that number. A `SEEK_END` in the nested program is wrong if the owner writes to the same slot while the nested program runs. Both sides of the demo write in turn, so the size is right when it matters.
- A fork that found the process table full used to leave the earlier result in place, so the caller saw a child that already existed and later waited on a pid that was gone. The call reports minus one with `EAGAIN` now and the caller is queued to continue, which is what lets the shell line count the refusal.
- The host has to resume the instance that owns a pipe after it fills it, because a local reader is only queued by the wake and nothing else runs that instance. Without the extra resume the script blocked on its own result pipe while every program on the other side waited for it.
- A relayed write of 200 bytes made the host copy the whole request into the 128 byte staging buffer, so 72 bytes past the buffer were overwritten and the parent returned 0 instead of 12014. The kernel now reports at most the staging size, so the host copies what fits and a blocking request asks for the rest on the next turn. This was also why `fork-relay-write-nonblock`, `fork-relay-two-writers` and `fork-poll-both-wakes` failed once in a full run and passed alone, since the overflow wrote into the shared statics that happen to follow the buffer.

- The heap bound is 1 MiB now. The arena table held one stride per process slot and the copy stopped at `MICROKERNEL_ARENA_MAX`, which was 16384, so a child lost every byte above it. `temp/fork-heap/run_heap.sh` measures three sizes in one run. A 32 KiB block at offset 8 from `__heap_base` and a 768 KiB block at 32784 cross the fork whole and the child reports 255 for both, where the same 32 KiB block reported 63 at the old cap. A third block of 512 KiB at 819224 raises the break to 1345712 bytes, past the 1048576 stride, and that fork returns minus one with errno 48, which is WASI `ENOMEM`. The probe prints `heap result small 255`, `heap result wide 255`, `heap third fork -1 errno 48` and `heap arena peak 1345712 limit 1048576 refused 1`, and it passes.
- The arena table had no entry for the pristine slot while the static and private tables have one. `save_libc_state(MICROKERNEL_PRISTINE_SLOT)` wrote `microkernel_arena_saved[8]` over the size array and four bytes past it. At the old cap the pristine arena was empty, so the overflow carried no heap bytes and the regression stayed green. The same write at the new stride would have put 1 MiB past the table, so the arena table holds `MICROKERNEL_MAX_PROCESSES + 1` entries now.
- A refused fork reported the right errno inside the kernel and the caller read zero. The image is saved before the request is handled and every resume loads it back, so the errno write was overwritten. The arena refusal and the process table full path save the image after the write now, and the probe reads 48 from the caller.
- The pass source was written against LLVM 23 and the current emsdk ships clang 24.0.0git. Three changes were needed in each plugin. `PassInfoMixin` moved to `llvm::detail`, with `RequiredPassInfoMixin` as the namespace level name. `PassBuilder` takes an `LLVMContext&` as its first argument. `llvm/IR/PassManager.h` is no longer pulled in by `PassBuilder.h`. The host `opt` is built from the commit the emsdk pins, so the plugin, the bitcode writer and the loader share one version.
- The coroutine frame grew by one word in LLVM 24. `temp/coro-toy/frame_copy.c` wrote the clone's spilled local at offset 24 under LLVM 23 and the clone returned the parent value. This build keeps the index at 24 and the spilled local at 28, and the toy reads 63300 after the offset moved. The kernel reaches the promise through the pass helpers and the region tables, so the fork demos do not depend on the layout.
- The r5 entry that said a child allocates at 4096 was wrong and is replaced by this one. The probe read the run result as the child code, and `microkernel_run` returns the root process result, so the 4096 came from a parent flag. The child code only reaches the parent through `waitpid`, and it is one byte, so offsets above 1 MiB wrap as well. With the parent recording the child status the probe measures a different picture. `temp/fork-grow/run_grow.sh` allocates a 768 KiB base block before the fork, then both processes allocate 512 KiB. The parent block lands at 786448 and the child block at 1310720. The child block is the parent break minus 16 bytes, so its chunk header sits in the last header of the parent block tail and its payload starts exactly at the parent break. The parent block scans clean because the parent image restore puts its own 16 bytes back. `sbrk(-65536)` returns minus one in this runtime, so the break can only grow and a resumed process cannot return to the break it had at the fork.
- `temp/fork-accept/run_accept.sh` is the single entry for the team fork acceptance. It builds one program that calls `fork`, `pipe`, `write`, `close`, `read` and `waitpid` from the libc headers, runs it headless under node and prints the raw output. The child writes a 22 byte payload and leaves with code 42. The parent reads 22 bytes, `EMX11 fork acceptance`, from the pipe and `waitpid` reports the child exited with 42. The child leaves by calling `exit(42)`, and the same script checks an exit in the root program and an exit from a helper two frames deep in another child.
- A linker level memory cap cannot bound one process. `temp/fork-bound/run_bound.sh` links the same bitcode with six memory settings. The static data ends at 10278784 bytes, so any `INITIAL_MEMORY` below that fails to link with `initial memory too small, 10278784 bytes needed`. With `-sABORTING_MALLOC=0` and the cap at 16, 12 or 10 MiB, the child takes 6488064, 2293760 or 196608 bytes and the parent takes 0, because the cap covers the instance and the process that runs first consumes it. The break reaches 6490240, 2295936 and 198784 bytes, so the 12 and 16 MiB caps pass the 1 MiB stride and the next fork is refused with `ENOMEM` 48, while the 10 MiB cap keeps the break at 198784 and the fork succeeds with 196608 bytes of heap for the whole program. Without `-sABORTING_MALLOC=0` the cap aborts the instance with `Cannot enlarge memory` instead of failing the allocation. A cap can keep the break under the stride or leave a client a usable heap, not both, so the per process bound has to come from the kernel.
- The browser check could not run in this sandbox, and the reason is not the fork pass. `build/artifacts/fork-hello/fork-hello.js` and `em-x11-default-host.js` were built, the page fetched the host bundle, the glue and the wasm with status 200, and the glue carried both `WebAssembly.Suspending` and `WebAssembly.promising`. The page created no canvas and logged no exception within 15 seconds, and the plain `hello` demo behaved the same way with the same build, so the demo does not reach its first window in this environment. `temp/fork-browser/check_browser.mjs` was left unchanged and the demo draws one extra `heap peak` line that a working browser run will report.
- `exit` and `_exit` end the calling process now. The pass rewrites both names, and `_Exit`, into `microkernel_request_exit` followed by a suspend the scheduler never resumes, so the frame parks and nothing after the call runs. The kernel applies the request to the process in the current window, keeps the low byte of the code, closes the descriptors of that process, wakes a parent parked in `waitpid` and raises `SIGCHLD` for a parent that installed a handler. The request names no process, so a program whose first statement is `exit` also ends with that code, because the root ramp runs before `microkernel_run` and the first turn picks the request up. `temp/fork-accept/run_accept.sh` reports `accept child exited 1 code 42`, `accept pipe bytes 22 of 22`, `accept root exit run 7` and `accept nested exit run 0 child 2 code 43`. An exit in the root still ends the instance, because the run reports the root code and stops waiting for children that are parked on the host. The nested case enters a helper frame above its caller, so the exit lands at a depth of two and only that child ends. A function whose return type is not i32 had no frame result slot, so the pass skipped it, printed `skip <name> return type is not i32` and left the libc calls in it. The accept program covered that fallback by exiting from a void helper, and the run then ended the whole instance with the libc code 9 instead of returning from the kernel. Round 19 lifts the limit for void, integer, float, double and pointer returns, so the accept program has no skipped helper now. The pass keeps the direct suspend markers and recomputes the suspendable set after the skips, so a caller that only reached a suspend through a skipped function goes back to a plain call.
- The exit request carries one flag word, so the two names differ the way the C library says. `exit` asks for a stdio flush and `_exit` does not. The kernel flushes with a weak `fflush` reference, which is a real call in a module linked through `emcc` and a null pointer in a bare bitcode probe, and the flush runs while the exiting image is loaded, so the bytes come from that process copy of the stdio state. The accept program writes `accept flushed bytes` into a named file through a buffered stream in one child and the same text in a second child, then leaves through `exit` and `_exit`. The parent reads both names back, so `accept flush exit run 0 child 2 code 44 bytes 20 text accept flushed bytes` and `accept drop exit child 3 code 45 bytes 0` are the flush itself. The bytes reach the module file system directly, like any unredirected `printf`, because the kernel descriptor table only covers the calls the pass rewrites. No `atexit` handler ran at this head, and a program that stacked one lost it. The next entries cover the round that connects the table.
- `SIGCHLD` is the fifth modelled number. The kernel raises it on every child exit, after the parent has been reaped, so a parent parked in a blocking `waitpid` gets its child and the handler runs with the result already in place instead of turning the wait into `EINTR`. The default action is ignore, so a pending bit with the default or the ignored form is dropped, and the kernel only queues the signal when the parent installed a handler. A handler still must not suspend, because the kernel calls it as a plain function at a turn boundary. `temp/fork-accept/run_accept.sh` prints `accept sigchld exit run 0 hits 1 number 17 child 2 code 51` for a parent that installs the handler with `SA_RESTART` through `sigaction` and then waits.
- A handler installed in the root ramp used to be lost. `accept_sigchld_main` runs up to its first suspend during the ramp, so `sigaction` lands in process zero before `microkernel_run`, and the table reset cleared it. The reset now carries process zero's handler, mask and flags across like the descriptor table and the pending request. The first version of the demo reported `hits 0 number 0`, which is what pointed at the reset.
- The `opt` that runs the pass and the headers the plugin builds against have to come from one build. This sandbox builds the host `opt` from the LLVM 24 commit the emsdk pins, `/workspace/llvm23-build` into `/workspace/llvm23-release`, and the plugin compiles against that tree's headers. That build declares only the `LLVMContext&` constructor of `PassBuilder`, so `runCoroutinePipeline` passes `module.getContext()`, and the earlier note about a 23.1.0 release package with a default constructor is superseded. `build_pass.sh` takes the C++ header tree from `/workspace/sysroot`, extracted from the Debian packages `libc6-dev`, `libstdc++-14-dev` and `linux-libc-dev`, and links the plugin against libstdc++.
- `temp/coro-toy/run_frame_copy.sh` reports 63300 at this head. At r9 it reported 63063 and failed, because the plugin then came from a different LLVM build than the `opt` and the frame index was 24 instead of 28. The plugin now builds from the same LLVM 24 tree as the host `opt`, so the probe reads the index it writes and the whole suite is 52 of 53. The one failure is `temp/fork-browser/run_browser.sh`, which stops at `vite is not installed under node_modules` because this sandbox has no JavaScript dependencies installed; the canvas check it holds is still outside the acceptance path.
- `exit` runs the registered callbacks now. `atexit` and `__cxa_atexit` are lowered to `microkernel_atexit` and `microkernel_cxa_atexit`, both with the signature of the libc name, so the call keeps its arguments and its result and does not suspend. The table lives in the process entry, one entry per registration, and an entry records whether the callback takes an argument, because a wasm indirect call checks the function type and an `atexit` callback takes none while a `__cxa_atexit` callback takes one. `finish_exit` runs the table newest first when the flush word is set, then flushes stdio, and drops the table without running it for `_exit`. The order is the single stack POSIX gives the two names.
- The question this round had to answer is whether a child that runs the table also clears the registrations of its parent. It does not, and where the table sits is why. A registration made in the root ramp lands in process zero before `microkernel_run`, the reset carries it across like the descriptor and signal tables, and a fork copies the entries into the child entry. The child runs its own copy and clears its own count. `temp/fork-accept/run_accept.sh` measures this. The parent registers two `atexit` callbacks and one `__cxa_atexit` callback before the first fork and reads `microkernel_root_atexit_count` after each child. The output is `accept atexit exit run 0 child 2 code 46 count 3`, `accept atexit again child 3 code 47 count 3` and `accept atexit drop child 4 code 48 count 3`. The handler lines are `accept atexit handler argument 64 tag 61`, `accept atexit handler second tag 61` and `accept atexit handler first tag 61` for the first child, the same three lines with tag 62 for the second child, and nothing with tag 63 for the `_exit` child. The count is three before and after every child, so a child run leaves the parent table alone, and the second `exit` child is what shows the inherited entries still fire after the first child has cleared its copy. The tag each handler prints is the value the child wrote into its own static data after the fork.
- The libc table is not used, and that is a choice with two costs. Calling musl's `__funcs_on_exit` needs a strong reference, and a strong reference stops a bare bitcode probe from linking without libc, the same reason the `fflush` reference is weak. Using it would also not answer the parent question differently, because that table sits in the libc static span the kernel already copies per process. The first cost is that a registration made inside a function the pass skips, which is any function with a struct or vector return, stays in the libc table and never runs. Round 19 turns the void helper into a frame, so a registration in a void helper now lands in the kernel table. The second is that a C++ static destructor registered by `__wasm_call_ctors` is in the same position, because the constructor functions are not transformed. The accept program covers the C path and one direct `__cxa_atexit` call, not a destructor from a global object.
- Two deviations remain. A process that returns from the top of its frame instead of calling `exit` does not run the table, so the root of the accept program leaves its three registrations unused even though a real `return` from `main` is `exit`. A child that ends through the libc `exit` inside a skipped helper also runs no callback, because its registrations are in the kernel table and that libc exit only runs the libc one.
- The toolchain entry above is superseded. This sandbox starts with no LLVM build of its own, so the host `opt` is built from the tarball the environment cache ships, `llvm-project` at commit `e5927fec`, which calls itself 23.0.0git, into `/workspace/llvm23-build` and `/workspace/llvm23-release`. The r10 sandbox had a newer tree whose API differs in two places. It names the mixin `RequiredPassInfoMixin` and takes an `LLVMContext&` in the `PassBuilder` constructor, while this tree has the namespace level `PassInfoMixin` and a `PassBuilder` whose first argument is a target machine with a default. The pass carries the three informational members itself and picks the `PassBuilder` constructor with `std::is_constructible`, so one source builds against both trees, and `temp/link-driver/forkable_link_pass.cpp` carries the same mixin. The C++ headers come from `/workspace/sysroot`, extracted from `libc6-dev`, `libstdc++-14-dev`, `libgcc-14-dev` and `linux-libc-dev`.
- The sysroot is not needed when the host has no libstdc++ headers. This sandbox has neither `g++` nor `gcc`, so the LLVM tools and the plugin are built with the C++ compiler in the ziglang wheel, and that compiler links its own libc++ statically. `build_pass.sh` gained a `STDLIB` variable. `libstdc++` keeps the release package path, and `none` compiles with the compiler headers and links the plugin through the compiler driver, so the string functions the plugin calls are part of the plugin. The host `opt` does not export those instantiations, because LLVM's generated export list covers its own symbols and the libc++ string functions are hidden, so the plugin has to carry them. The build is `CXX=/workspace/tc/cxx STDLIB=none ROOT=/workspace/llvm23-release`, with the plugin at `tools/fork-pass/forkable_coroutinize.so`.
- `temp/coro-toy/frame_copy.c` no longer names the spill offset. It reads the parent frame word that holds `seed + 1`, writes the clone marker there and reports the offset it found, which is 24 in this tree and was 28 in the r10 tree. `temp/coro-toy/run_frame_copy.sh` prints `run_frame_copy(20) = 63300 spill offset 24` and passes, so the toy measures a copied frame instead of the LLVM version.
- The two JSPI probes need a runtime with the engine API. The node in the environment cache is 22.16.0 and refuses to instantiate the module with `Assertion failed: JSPI not supported by current environment`, while node 24.24.0 provides `WebAssembly.Suspending` and both probes run. The runtime is part of the environment and not of the pass, so the suite entry records which node ran it.
- The whole suite is 52 of 53 with node 24.24.0, the host `opt` and the plugin from one build, and every plugin probe built from the same headers. The one failure is `temp/fork-browser/run_browser.sh`, which stops at `build/artifacts/fork-hello/fork-hello.js is missing, build the target first` and needs the demo build and `node_modules`, so it stays outside the acceptance path.
- `sigwait` and `sigwaitinfo` take a pending signal from the set now. Both calls share `microkernel_request_sigwait`, which keeps the set, the two output pointers and a flag that names the call in the process entry. The kernel resolves the request before the frame resumes, picks the lowest pending number in the set, removes its bit and writes the number, and for `sigwaitinfo` it fills `si_signo`, `si_code`, `si_pid`, `si_uid` and `si_status`. The request does not suspend the handler, so a caller that blocked the signal gets the number back instead of a call. `temp/fork-sigwait/run_sigwait.sh` prints `sigwait parent 0 child 2 number 10 pending 0 hits 0`, `sigwait info 17 signo 17 source 2 code 1 status 60`, `sigwait reaped 2 code 60` and `sigwait result 7`.
- `SIGCHLD` is recorded for a parent without a handler when the signal is blocked. The r10 kernel returned from `notify_child_exit` for both the default action and the ignored form, so a parent that blocked `SIGCHLD`, forked a child and called `sigwait` had no bit to take and the run ended with every process parked. The function now records the bit for an installed handler and for a blocked signal with the default action, and keeps returning for an unblocked default action, because the delivery point drops that bit at once on Linux too. The accept entry measures the new case with no handler, `accept sigwait run 0 block 1 masked 1 before 0 wait 0 number 17 after 0 child 2 code 54 info 17 signo 17 source 3 sourcecode 1 sourcestatus 55 child2 3 code2 55 unblock 1`.
- The first version of the probe let the child return 60 from its top frame, and the parent never saw `SIGCHLD`. The child exit path for a returned top frame called `wake_waiting_parent` and nothing else, so only a lowered `exit` recorded the signal, which the earlier accept cases used. Both paths call `notify_child_exit` now, and a child that returns ends like a child that calls `exit` for the signal and for the wait.
- The signal record is one entry per number, so a second signal of the same number before a take replaces the sender and the status. A standard signal collapses into one pending bit on Linux as well, so the loss only shows for a caller that wanted two `SIGCHLD` details from two children, which the kernel cannot give. The suite is 51 of 54 in this sandbox. The three failures are environmental. `fork-browser` stops at the missing demo build and `vite`, and both `fork-jspi` scripts stop because the node 22.16.0 in the environment cache has no `WebAssembly.Suspending`, which the recorded node 24.24.0 does. The new `temp/fork-sigwait/run_sigwait.sh` passes, so the count above the old 53 is the new probe. The record is a queue of instances now, so the r13 note above is superseded for real time numbers, and a standard number still keeps one instance.
- This sandbox started with no LLVM build, so `temp/fork-sigwait/build_llvm_host.sh` rebuilds the host `opt` from the cached tarball, about 20 minutes on five cores with `-DLLVM_TARGETS_TO_BUILD=WebAssembly`, then merges the source and generated headers under `ROOT/include` so `build_pass.sh` finds them with its single `-I`. Both plugins load into that `opt`. A run of the suite needs the second plugin as well, built with `temp/link-driver/build_pass.sh` under the same `CXX=/workspace/tc/cxx STDLIB=none ROOT=/workspace/llvm23-release`, or `temp/link-driver/run_link_driver.sh` stops at the missing `.so`.
- The kernel read the timeout object of `sigtimedwait` at the wrong offset. Emscripten uses a 64 bit `time_t`, so `struct timespec` puts `tv_nsec` at byte 8 and the second 32 bit word is the upper half of `tv_sec`. The first build read that word, so every positive timeout measured zero and returned `EAGAIN` at once, and the accept case printed `elapsed 0`. The conversion reads the struct now, and select reads `tv_usec` from `struct timeval` for the same reason.
- The first queue version took the signal through the wait set while it ran a handler, so a deliverable number whose handler should run could leave the queue without a call. Delivery takes the instance of the number it is delivering now, and the wait set only decides what a take returns.
- The whole suite is 51 of 54 at this head, the same three entries as r13. `temp/fork-browser/run_browser.sh` stops at the missing `build/artifacts/fork-hello/fork-hello.js`, which needs the demo build and `vite`. `temp/fork-jspi/run_chain.sh` and `temp/fork-jspi/run_coexist.sh` abort with `Assertion failed: JSPI not supported by current environment` under node 22.16.0 from the environment cache; the recorded node 24.24.0 provides `WebAssembly.Suspending`. None of the three is a fork regression, and both scripts this round changed pass.

## Three argument handlers

- The `SA_SIGINFO` form exists now. `microkernel_sigaction` already kept `sa_flags`, so the delivery decides by `SA_SIGINFO` and calls the same pointer as `void (*)(int, siginfo_t *, void *)`. The structure is the one the take filled, so `si_signo`, `si_code`, `si_pid` and `si_status` belong to the delivery that ran the handler rather than to the newest one recorded.
- Emscripten ships a `ucontext.h` that declares `struct __ucontext` and never defines it, so there is no `ucontext_t` to hand over. The kernel owns the third argument instead, a sixteen byte frame with a magic word, the `sa_flags` value, the parked request kind, the signal number, the mask before the handler and the mask it runs under. A handler that reads the sender has the structure, and a handler that wants the mask has the frame. The interrupted machine state is not in it, because delivery happens at a turn boundary and no instruction was interrupted.
- `sigreturn` has no declaration in the C library, because a real program reaches it through the trampoline the kernel installs. The pass lowers calls named `sigreturn` and `rt_sigreturn` into `microkernel_sigreturn`, which checks the magic and records a flag. A copied frame has no trampoline to unwind, so the handler still returns to the kernel, and the kernel then keeps the mask the handler ran under instead of putting the pre delivery mask back. A pointer without the magic is refused with `EINVAL`, so a handler cannot make the kernel read an object it does not own.
- The first build lowered `sigreturn` only inside the functions that become coroutines. A handler is a plain function and never becomes one, so its call survived and `run_accept.sh` stopped at `FAIL a libc call survived the pass, call i32 @sigreturn(`. The lowering walks every definition now and runs before the frame transform, so a call inside a coroutine is replaced once and a call inside a handler is not missed.
- The check that separates the two restore paths is the mask after the handler. The handler runs with `SIGCHLD` added to its mask, so a normal return restores the pre delivery mask without it, and a `sigreturn` keeps the mask it ran under. The case reads `SIGCHLD` blocked and `SIGUSR1` not blocked after the handler returned, with `SA_RESTART` set so the wait behind the handler is not interrupted.
- The magic the case compares is 1397311302, which is `0x53494746`. The first version of the check used a miscalculated decimal value and the run reported the right magic against the wrong expectation, which is a defect of the check and not of the kernel.
- The whole suite is 51 of 54 at this head, with the same three entries as r13 to r15, so no fork regression comes with this round. A forced relink of `temp/fork-cmake-check/run_check.sh` needs the JavaScript dependencies of the Emscripten checkout, and the cached emsdk has no `node_modules` beside `tools/acorn-optimizer.mjs`, so the first suite run stopped that script at `Cannot find package 'acorn'`. `npm install --no-save acorn@8` inside `upstream/emscripten` fixes it and the check passes, and that is an environment gap rather than a repository change.
- `temp/fork-accept/run_accept.sh` passes 30 checks and prints `accept siginfo run 0 install 1 calls 1 signo 17 source 2 code 1 hstatus 61 frame 1397311302 flags 268435460 null 0 sigret 0 chldblocked 1 usr1blocked 0 bad -1 baderrno 28 reaped 2 reapedcode 61`. The flags word is `SA_SIGINFO` 4 plus `SA_RESTART`, the refusal is `EINVAL` 28, and the wait behind the handler still reaped the child with code 61.

## Stopped and continued children, and waitid

- `SIGSTOP`, `SIGTSTP` and `SIGCONT` are modelled as three more numbers, and a stop takes the process out of the run queue instead of ending it. The new state `MICROKERNEL_STATE_STOPPED` keeps the frame, the descriptors and the signal table untouched, and the scheduler skips the entry until a resume puts it back as runnable. A stop cannot be caught, blocked or ignored, so `record_signal` never queues an instance for it and the handler table is not consulted. A resume drops a stop the parent has not taken yet, because the child is no longer in the stopped state that event described, and it still queues a `SIGCONT` instance for a caller with a handler or a `sigwait` set.
- A child event is one of an exit, a stop and a resume, and `collect_child_event` reports them in the order the child produced them. The parent entry keeps `stop_signal`, `stop_pending` and `continue_pending` for the two job control events, and an exit clears the stop because an ended child has no later state. The wait status a stop returns is the signal in the second byte and `0x7f` in the low byte, and a resume returns `0xffff`, which are the shapes `WIFSTOPPED`, `WSTOPSIG` and `WIFCONTINUED` read. A `waitpid` accepts a stop only with `WUNTRACED` and a resume only with `WCONTINUED`, and a kind the caller does not accept stays in the table for a later call.
- `waitid` is lowered beside `waitpid` and reports through `siginfo_t` instead of a status word. The request carries the id type, the id, the structure pointer and the option bits, and the completion writes `si_signo` as `SIGCHLD`, `si_code` as `CLD_EXITED`, `CLD_KILLED`, `CLD_STOPPED` or `CLD_CONTINUED`, `si_pid` as the child and `si_status` as the code, the signal or the stop number. `P_ALL` matches every child, and `P_PGID` matches the children in the group it names, because groups are modelled now. `WEXITED`, `WSTOPPED`, `WCONTINUED` and `WNOHANG` follow the same rules as the `waitpid` flags, and `WNOWAIT` reports an event without taking it, so the slot and the flag stay for the call behind it. The call returns zero on a report, including a `WNOHANG` form that found nothing, and minus one with `ECHILD` when the process has no child left.
- The first build wrote the stop status as `0x7f00 | number`, so the signal sat in the low byte, `WIFSTOPPED` read false and `WSTOPSIG` returned 127. The status is `number << 8 | 0x7f` now and the accept case reads stopped 1 and signal 19.
- A failed wait lost its errno, because the image is saved before the turn handles the request and the resume loads the saved copy back over the write. The `ECHILD` path saves the image after the write now, the same defect the arena refusal had.
- A module instance that runs several of the accept programs carries the handler table of the previous run into the next one. `microkernel_init` keeps the current process zero entry as the ramp state, which is what a program that registers a handler before the first turn needs, but a finished run leaves its handlers in that entry too. The `SIGCHLD` handler of the sigchld pending case was still installed when the waitid case ran, so the stop and resume events interrupted its wait with `EINTR` 27 and the waitid case now asks for `SIG_DFL` itself. Telling a real ramp registration from a leftover needs a run generation in the entry and is still open.
- `temp/fork-accept/run_accept.sh` passes 28 checks and prints `accept waitid run 0 stop 2 status 4991 stopped 1 stopsig 19 cont 0 contpid 2 contstatus 65535 conterrno 0 final 2 finalcode 57 info 0 signo 17 infopid 3 code 1 statusinfo 58 reaped -1 reaperrno 10 nowait 0 nowaitpid 4 nowaitcode 1 nowaitstatus 59 nowaitreaped 4`. The stop is real, because the child raises it before it suspends and the parent enters `waitpid` with an empty table. The resume status is the single word, the child then exits with 57 after the resume, the `waitid` call reports the second child and reaps it, so the `waitpid` behind it returns minus one with `ECHILD`, and the `WNOWAIT` call leaves the third child for the `waitpid` that follows.

## Process groups and sessions

- A process entry carries a group id and a session id, both inherited at the fork, and the root of an instance starts with `1` in each. `getpgrp`, `getpgid`, `getsid`, `setpgid` and `setsid` are lowered to kernel calls by name, the same way `sigreturn` is, because a handler is a plain function and never becomes a coroutine. The lowering walks every definition in the module before the frame transform, so a call inside a handler and a call inside a coroutine are both replaced once.
- `getpgid` and `getsid` read a pid of zero as the caller and report `ESRCH` 3 for a pid that is not in the table. `setsid` returns the caller pid as the new session and group id, and refuses with `EPERM` 1 when the caller is already a session leader. `setpgid` accepts the caller or one of its children and reports `ESRCH` otherwise, `EINVAL` 28 for a group below one, and `EPERM` for a session leader or for a group that has no member in the target session and is not the target pid itself. That last rule is how a shell creates a group before the child has run.
- `kill` reads a negative pid as a group and zero as the caller group. Every live process whose `pgid` matches receives the signal, and a `-1` broadcast skips the caller and pid 1, the way a real kernel keeps a broadcast away from init. Entries that are free, exited or running in another instance are skipped, and a group with no member reports `ESRCH`. Permission is not modelled, because every process of one instance is the same user.
- `waitpid` with a negative pid and `waitid` with `P_PGID` match children by group. A target of zero matches the caller group, `-1` matches every child and any other negative target matches the children whose group equals its absolute value. `count_waitable_children` uses the same predicate, so a parent parked on one group is woken by a member of that group and not by a child in another.
- The accept program measures the set. The root reads `pgrp 1 sid 1 self 1`, its own `setsid` returns -1 with errno 1, a child that calls `setsid` reports its own pid for all three fields, and a second child is put in a group of its own by the parent. The parent sends `SIGTERM` to `-child`, takes the exit through `waitid(P_PGID)` and the `waitpid` behind it reports -1 with `ECHILD` 10. The line is `accept group run 0 pgrp 1 sid 1 self 1 rootsetsid -1 rooterrno 1 record 12 spid 2 spgrp 2 ssid 2 sreaped 2 child 3 setpgid 0 getpgid 3 kill 0 info 0 infopid 3 infocode 2 infostatus 15 reaped -1 reaperrno 10`.
- What a terminal driver would still need is absent. There is no controlling terminal and no foreground group, so `tcsetpgrp`, `SIGTTIN` and `SIGTTOU` have nothing to act on. An orphaned group does not get `SIGHUP` and `SIGCONT`, and a group stop is not one event, because `kill` delivers to each member in table order and a parent takes one `CLD_STOPPED` per child. A wait cannot name a session either, so `P_PGID` is the last id type the kernel reads.
- `temp/fork-accept/run_accept.sh` passes 33 checks, three of them new, and `temp/fork-sigwait/run_all.sh` is 51 of 54. The three failures are the ones r13 to r16 already record, and none is a fork regression. `temp/fork-browser/run_browser.sh` stops at the missing demo build, and the two `temp/fork-jspi` scripts abort under node 22.16.0 because it has no `WebAssembly.Suspending`. The first run also stopped `temp/fork-cmake-check/run_check.sh` at `Cannot find package 'acorn'`, because this sandbox had no `node_modules` beside `tools/acorn-optimizer.mjs`. `npm install --no-save --cache /tmp/npm-cache acorn@8` inside the cached `upstream/emscripten` fixes it, the script then prints `fork-hello parent 22 child 21`, and the count above is the rerun. `$HOME/.npm` is not writable here, so the cache flag belongs to the command.

## SIGKILL on a stopped child

- `SIGKILL` 9 is a modelled number now, and it is the one number that never reaches the handler table or the pending queue. `record_signal` ends the target at the delivery point, before the stop path, before the ignored check and before `enqueue_signal_instance`, so a stopped child leaves the run queue at once and the parent is woken with a `CLD_KILLED` event. The untaken stop event is dropped by `end_process_with_signal` together with the resume event, because a process that died has no later state to report.
- `signal` and `sigaction` refuse `SIGKILL` and `SIGSTOP` with `EINVAL` 28 and leave the table as it was, and `sigprocmask` drops both bits from whatever the caller named. That is the rule Linux applies to a number that cannot be caught or blocked, and it means the kill path cannot be intercepted by a program that installs a handler for it by mistake.
- The wait status of a signal death is the number in the low byte now, which is the shape `WIFSIGNALED` and `WTERMSIG` read. The old form put `128 + number` in the high byte, which is the shell convention and not the wait status, so a parent that checked `WIFSIGNALED` read false for a killed child and took the exit code 137 instead of the signal 9. `exit_code` keeps the `128 + number` form because the run result reports it, and the two are written from the same event in `collect_child_event`.
- The `temp/fork-signals` probe read the kill of its first child as `(status >> 8) & 0xff`, which is 143 under the old form. It reads `WTERMSIG` now and the packed result is `1 * 1000000 + 15 * 10000 + 3 * 100 + 43 = 1150343`, because 15 is the `SIGTERM` that ended the child. A program that prints the shell form has to add 128 itself.
- The accept case covers the boundary from three sides. Child 2 stops, the parent takes the stop with `waitpid` and `WUNTRACED`, and the kill behind it comes back as a signal death. Child 3 stops with its event kept by `waitid` and `WNOWAIT`, so the kill lands on a child whose stop status is still waiting for its parent, and the `waitpid` that follows still reports the kill. Child 4 is the same order through `waitid`, whose `siginfo_t` reports `CLD_KILLED` 2 with status 9. The line is `accept kill run 0 stop 2 stopped 1 stopsig 19 kill 0 pid 2 signaled 1 term 9 stopped2 0 untaken 0 untakenpid 3 untakensig 1 untakenterm 9 untakenstopped 0 info 0 infocode 2 infostatus 9 gone -1 goneerrno 3 install -1 installerrno 28 blocked 0 stopblocked 0`.
- The three sub-cases passed on the first build, so this part has no defect line. The refusal values come from the same run, `signal(SIGKILL, handler)` reports -1 with `EINVAL` 28, and a mask that names `SIGKILL` and `SIGSTOP` reads back clear.
- The wait status change reached two probes that read the old form. `temp/fork-signals` reads `WTERMSIG` now and returns 1150343 instead of 2430343, and `temp/fork-sigpipe` does the same for its `SIGPIPE` child and returns 121307 instead of 134107. Both numbers move because the signal number sits in the low byte and the high byte is no longer `128 + number`.

## A sleep behind the wait deadline

- The deadline loop used to spin on the clock, because a copied frame cannot yield the wasm thread. A 25 millisecond `sigtimedwait` that finds nothing made 103098 passes of that loop in the probe below, so the wait was a busy wait in the literal sense.
- `MICROKERNEL_HOST_SLEEP` adds one hook, `microkernel_host_sleep_milliseconds`, which the kernel calls with the whole remaining span instead of reading the clock again. The hook is a build option like `MICROKERNEL_HOST_POLL`, so the other probes keep the spin and pay nothing. The kernel keeps three counters for the probe, the passes of the loop, the sleep calls and the milliseconds asked for, and they are shared globals because they describe the kernel rather than a process image.
- The accept library for the hook is `temp/fork-accept/sleep_library.js`, and the body is `Atomics.wait` on a `SharedArrayBuffer` cell. Node blocks the current thread for it, and a browser allows it in a worker. A host with an out of band wake can notify the cell and the sleep returns early, which is why the loop re-reads the clock after every sleep instead of assuming the span passed.
- The first run of the accept case stopped at `FAIL accept_sleep_main was not turned into a coroutine`. The suspendability wave of the pass listed `fork`, the descriptor calls, `poll`, `select`, `sigsuspend`, `waitpid`, `waitid` and `exit`, and it did not list `sigwait`, `sigwaitinfo` or `sigtimedwait`. Every earlier program that called one of the three also called something else that suspends, so the gap never showed, and a function that only waits on a signal stayed a plain function whose `sigtimedwait` was the libc one. The three numbers are part of the wave now.
- With the hook the same 25 millisecond wait makes two passes and one sleep call, and the run prints `accept sleep run 0 result -1 errno 6 elapsed 26 passes 2 calls 1 sleep 25`. The build without the macro and without the library prints `spin sleep run 0 result -1 errno 6 elapsed 25 passes 103098 calls 0 sleep 0`, so the two numbers are the difference between a sleep and a spin.
- A `sigtimedwait` that reports a signal is unaffected, because the deadline is cleared when the take resolves the request. The sleep only happens when nothing else can run, which is the same condition the spin had.
- `temp/fork-accept/run_accept.sh` passes 38 checks, five of them new, and `temp/fork-sigwait/run_all.sh` passes the suite with the same three environmental failures the earlier rounds record. `temp/fork-browser/run_browser.sh` needs the demo build and vite, and the two `temp/fork-jspi` scripts abort under node 22.16.0 because it has no `WebAssembly.Suspending`. `temp/link-driver/run_link_driver.sh` needs `temp/link-driver/forkable_link_pass.so`, which the script does not build itself; `CXX=/workspace/tc/cxx STDLIB=none ROOT=/workspace/llvm23-release bash temp/link-driver/build_pass.sh` produces it and the probe then passes. Both plugin builds need `ZIG_GLOBAL_CACHE_DIR` and `ZIG_LOCAL_CACHE_DIR` because `$HOME/.cache/zig` is not writable here, and the cached emsdk ships `node_modules` with `acorn`, so the cmake check no longer needs the npm install.

## Return types besides i32

- A function whose return type was not i32 had no frame, so the pass reported `skip <name> return type is not i32` and left the libc calls in it. A void helper that called `exit` then ended the whole instance with code 9 instead of ending its child, which the accept program measured as the process status. Round 19 removes that limit for every wasm value type.
- One promise layout now carries all of them, `{i32 done, i32 result_low, i32 result_high, ptr child, ptr next}`. The result is the two halves of a 64 bit cell, so an i32, i64, float, double or pointer return needs no per type struct and no alignment above four. The kernel struct gained `result_high` and still reads only the low half through `forkable_frame_result`, which is the process exit code, and `next`, which links the frame list.
- A return value is widened to 64 bits when it is stored. An integer narrower than 64 bits is sign extended, so a negative i32 comes back negative; an i64 is stored as it is; a float becomes its 32 bit pattern zero extended; a double is bitcast to i64; and a pointer is converted with `ptrtoint`. The frame that reads the cell reverses the step with `trunc`, `bitcast` or `inttoptr`, so the callee call site gets a value of the callee return type and `replaceAllUsesWith` stays type correct.
- `lowerReturns` builds a phi of the function return type instead of a fixed i32 phi, stores the two halves and sets `done`. A body that ends in a noreturn call has no return instruction at all, which is the shape of `static void helper(int code) { exit(code); }`, so `lowerReturns` treats an empty return list as done and the frame never reports done. The kernel ends the process on the exit request, so nothing resumes such a frame and no reader sees the unwritten cell.
- The original function is still rebuilt as a driver with its own signature. The emitted `forkable_drive_frame` returns the raw 64 bit cell, and each driver narrows or reinterprets it, so `define i64 @accept_typed_fork_value`, `define double @accept_typed_half`, `define ptr @accept_typed_text` and `define void @accept_void_leave` are all real drivers over coroutines.
- The callee trampoline loads the child cell and converts it to the call type. A void callee has no value and the call site continues without a replacement, which is the only branch that differs from the i32 form.
- `temp/fork-accept/accept.c` adds two cases. `accept_void_main` forks and the child leaves through `accept_void_leave`, a void helper whose only statement is `exit`, so the run prints `accept void exit run 0 child 2 code 9` and returns 0. `accept_typed_main` calls an i64 helper that forks and waits, a double helper that suspends, a pointer helper that suspends, and a void helper that writes to a pipe, then reads the pipe back. The run prints `accept typed run 0 wide 1 half 1 text 1 bytes 5`, so the 64 bit value is `3000000007`, the double is `4.5`, the pointer reads `typed` and the void writer moved five bytes.
- `bash temp/fork-accept/run_accept.sh` passes 39 checks. The new ones are the four coroutine shapes, the five driver signatures, the absence of any `skip` line, the absence of a libc `exit` call, and the two run lines above. The void case no longer needs a process status to tell the kernel path from the libc path, because the run returns 0.
- `bash temp/fork-sigwait/run_all.sh` runs 54 scripts and passes 51. The three failures are the same environmental ones r18 records. `temp/fork-browser/run_browser.sh` needs vite, and the two `temp/fork-jspi` scripts abort under node 22.16.0 because it has no `WebAssembly.Suspending`. No probe failed for a return type reason, and `temp/coro-toy/run_frame_copy.sh` still reports 63300, because the promise keeps `done` at frame offset 8 and the low result half at 12.
- The first build stopped at `FAIL the void helper was not turned into a coroutine` and the pass log said `failed to transform accept_void_leave`. The body of that helper is a single noreturn call, so clang emits no `ret` instruction, and `lowerReturns` read the empty return list as a failure. The fix is the empty list rule above. The second run failed the same check for a different reason, the helper is `static`, so its coroutine has internal linkage and the check looked for `define ptr`; the check accepts any linkage now.
- What still skips is a struct or vector return, an invoke, and a shape outside the value types. The skip is reported, the suspendable set is recomputed, and the function keeps its libc calls, so the fallback is the same as before for those shapes. The one mechanism rule is unchanged, a function uses copied frames or JSPI and never both.
- A direct driver call of a noreturn frame can still spin, because `forkable_drive_frame` resumes a frame that already ended when the cell stays at done 0. The calls in the accept program reach such a helper through a callee trampoline inside a process the kernel ends, so the path is not exercised there. A driver level stall guard is the next fix if a real client calls an exit helper from outside a frame.

## A root result wider than the status byte, and the end of a frame

- The root frame packs its return value into one 64 bit cell and the kernel read the low half of it through `forkable_frame_result`, an i32 accessor. A root whose return type is i64 or double reached the run result through that truncation. The pass now emits `forkable_frame_result_wide`, which loads both halves and returns the whole cell, so the narrowing happens once in the kernel and not inside the frame.
- `microkernel_state_root_result_word` keeps the word for the probe and `process->exit_code` takes its low 32 bits, the width a wasm value has. A root that returns 7 still ends the instance with 7 and a root that returns `0x100000042` ends it with 66. The first attempt narrowed to the status byte with `end_process`, which broke every probe that packs several numbers into its return value: `temp/fork-signals` returned 135 instead of 1150343 and the run reported `FAIL expected signals parent 1150343`. The run result is not a wait status, and the 8 bit narrowing belongs to the wait path alone.
- A frame whose body only calls `exit` has no return instruction, so `lowerReturns` has nothing to lower and `done` is never stored. The driver loop read done and the empty child slot as "not finished yet" and resumed the frame again, which resumes a coroutine that already reached its final suspend. Measured with the r19 plugin, a program that calls `_exit` through its driver never printed its first line and the node run was killed by a 30 second timeout.
- The fix is a sixth promise word, `ended`, at index 5. The exit suspend stores 1 into it before `coro.save`, so the frame is marked at the moment it parks on the exit path. `forkable_frame_ended` reads the word and `forkable_drive_frame` stops on `done || ended`. A stall guard that watched for a turn without progress would not work, because a marker suspend that parks a frame again also makes no progress and has to be resumed.
- The prologue initializes the new word to zero. CoroSplit copies the promise into the frame byte for byte, so a field the prologue leaves alone reaches the frame with whatever the alloca held. The first attempt left it alone and the run printed `probe 0` with no resume at all, because the garbage word made the driver stop before the frame ran. The accept case caught the same thing as `FAIL the noreturn direct case reported run 0`.
- `temp/fork-accept` adds three cases. `accept_wide_main` returns `0x100000042` from its root and `accept_double_main` returns the double whose bit pattern is `0x100000043`, both with a high half that is not zero. The run prints `accept wide root run 66 word 4294967362` and `accept double root run 67 word 4294967363`. `accept_dead_end` is a static helper whose only statement is `_exit`, and `em_x11_fork_accept_noreturn_direct` calls it through its driver with no kernel turn in between. That case runs in its own node invocation, because the exit request it raises stays pending with no kernel to consume it.
- `bash temp/fork-accept/run_accept.sh` passes 43 checks. The new ones are the two coroutine shapes, the noreturn coroutine and its driver, the two accessors, the end marker read in `forkable_drive_frame`, the exit request in the noreturn frame, and the three run lines above.
- `bash temp/fork-sigwait/run_all.sh` runs 54 scripts and passes 51. The three failures are the same environmental ones r18 records. `temp/fork-browser/run_browser.sh` needs vite, and the two `temp/fork-jspi` scripts abort under node 22.16.0 because it has no `WebAssembly.Suspending`. `temp/link-driver/run_link_driver.sh` needs its own plugin, which is gitignored and built by `temp/link-driver/build_pass.sh` with the same `STDLIB=none` line; after that build it prints `exported child_value() = 42` and passes.
- The plugin was built with `CXX=/workspace/tc/cxx STDLIB=none`, the zig c++ wrapper the host opt was built with, because this sandbox has no `/workspace/sysroot` for the libstdc++ headers the emsdk clang++ path needs. Both sides then use libc++, which is what the `STDLIB=none` branch of `build_pass.sh` exists for.
- A frame that calls `exit` still returns to its caller when the call site is a callee trampoline and the driver is running with no kernel. The kernel path ends the process and nothing runs after the call, while the direct path continues past the call with the child result cell as the callee value. The next step is a parent marker, where the trampoline marks the caller ended when the child it drove reported ended.

## A caller that stops when its callee ended

- The callee trampoline waited for the child, read its result cell and let the caller continue. A child that ended through exit never writes that cell, so a caller in the direct driver path read a stale value and ran every statement after the call. The kernel path hid the problem, because the process ends before the caller frame is resumed.
- The trampoline now reads `forkable_frame_ended(child)` once the child reported done. A child that ended branches to a block that sets the caller's own end marker and jumps to the coroutine cleanup, so the caller's driver stops at the same call and every caller above it unwinds the same way. A child that returned takes the old path and the result cell is read as before, so the kernel path and every probe that returns normally are unchanged.
- The measured difference on the same program with the two plugins. The r20 plugin prints `accept noreturn direct begin`, `accept noreturn direct continued`, `accept noreturn direct run 1` and `accept noreturn direct returned`. The r21 plugin prints only `accept noreturn direct begin`. The probe line under the call and the host lines above it are both gone, which is what a real exit does to a caller chain.
- The case runs with `node run.mjs noreturn`. The checks are the begin line, the absence of the continued line and the absence of the run line, and exit status 0 separates the unwind from a trap.
- Calling the probe through a function pointer to keep `main` out of the chain is refused by the pass with `LLVM ERROR: forkable: an indirect call may reach a suspendable function`. The case uses a direct call instead, so the host's own prints belong to the unwound chain, the same as a real exit.
- The rule the change follows is the Linux one, where `exit` ends the calling process and never returns to any of its callers, and the parent process keeps running in its own copy. HardwareJS treats fork and exit as machine operations on a per address space memory, so a child that exits ends its own address space and cannot resume a frame in the parent. The direct driver path has no address space to end, so the closest behaviour is to stop the frame chain that called the exit helper, which is what the caller marker does.
- `bash temp/fork-accept/run_accept.sh` passes 43 checks. The new IR check is that the caller coroutine of the noreturn probe calls `forkable_frame_ended`.
- `bash temp/fork-sigwait/run_all.sh` runs 54 scripts and passes 51. The three failures are the same environmental ones r20 records. `temp/fork-browser/run_browser.sh` needs vite, and the two `temp/fork-jspi` scripts abort under node 22.16.0 because it has no `WebAssembly.Suspending`.

## The exit code an unwound chain carries, and the indirect call rule

- The end marker told a caller that its child had ended, but the result cell was still whatever that caller last wrote, which is zero after the prologue. A direct driver call could see that the chain stopped and could not see the code.
- The exit suspend now writes the code into the frame's own result cell before it parks, through `packResult` and `storePackedResult`, and the callee trampoline copies the child cell into the caller cell when the child ended. The code climbs one trampoline at a time, and the outermost driver hands it to C.
- Measured on the same accept program. Plugin r21 prints `accept noreturn direct begin` for `node run.mjs noreturn` and exits 0. Plugin r22 prints the same line and exits 70, which is `DEAD_END_CODE`. The chain in that program is the host main, the probe and a middle frame, so the number crossed two end markers before the module return value carried it out.
- The kernel path is untouched, because it ends the process on the request and never resumes the caller. A frame that returns normally still writes its own result in `lowerReturns`, so the exit code write happens only on the path that parks.
- The indirect call rule is measured in both modes now instead of only being stopped. `temp/fork-accept/host_indirect.c` calls the noreturn probe through a function pointer. Strict mode stops the module with `[forkable-coro] bounded main reason indirect call may reach suspendable ...` and then `forkable: an indirect call may reach a suspendable function. Rebuild with forkable-coroutinize-bounded to run the callee to completion`. The bounded pipeline builds the same module, runs the callee to completion inside the indirect call, and main reads 70.
- The strict stop stays the default because a bounded callee that reaches fork gets no kernel turn. Measured with a small program whose indirect callee calls `fork`, the bounded pipeline prints `bounded fork 5`, which is the child branch taken inside the same instance and the parent branch never taken, so the request was recorded and nothing performed it. A silent bounded fallback would turn that into a wrong answer instead of a build error.
- The reason the site cannot park its caller is the missing target. A parked caller has to resume at the call, and the pass needs the callee to build the trampoline, which an indirect call does not give it. Bounded mode keeps normal call semantics at the site, so the callee runs on the same stack and the kernel gets no turn while it runs.
- `bash temp/fork-accept/run_accept.sh` passes 45 checks. The new ones are the exit status of the unwound chain, the strict stop lines, and the bounded run result.
- `bash temp/fork-sigwait/run_all.sh` runs 54 scripts and passes 51. The three failures are the same environmental ones r21 records, `temp/fork-browser/run_browser.sh` needs vite and the two `temp/fork-jspi` scripts abort under node 22.16.0 because it has no `WebAssembly.Suspending`.

## An indirect call that parks its caller

- The r22 pass stopped strict mode at an indirect call that could reach a frame. The stop named the site and had no target, so the caller kept normal call semantics and a bounded callee that forked recorded a request no turn performed.
- The pass now resolves the whole candidate set of an indirect site. A candidate is a definition whose address is taken, whose function type equals the call type, and which needs a frame. One candidate is enough to make the caller a frame, and the caller is ordered after every candidate, the same dependency a direct callee has.
- The site becomes a chain of pointer comparisons. A match jumps to a trampoline that calls that candidate's coroutine, stores the child handle in the caller promise and parks the caller. A pointer outside the set falls through to the original indirect call, which keeps normal call semantics and is safe because no other function of that type is suspendable.
- Every trampoline shares one resume block, because the parked frame and the child slot name the callee. The block reads the child, checks the end marker, copies the exit code up on the ended path and unpacks the return value on the normal path, then joins the fallback through a phi at the original continuation.
- Strict mode now builds a site whose candidates are all transformable. It still stops when the caller was skipped or a candidate has no supported shape, and bounded mode still covers a cycle that leaves a candidate without a coroutine.
- The rule is the Linux one. A fork is an operation on the calling process, and both branches continue from the same call in their own copies. Running the callee to completion on the caller's stack can only follow one branch, so the caller has to park and let the kernel schedule a frame it can copy.
- `bash temp/fork-accept/run_accept.sh` passes 48 checks and exits 0, against 45 in r22. The new case prints `accept indirect run 0 worker 0 child 2 code 62 parent 1 bytes 20 of 20` and the payload, so the worker was reached through a function pointer inside a kernel run, the child branch wrote and left with 62, and the parent branch read the pipe and reaped the child.
- The same case has a second candidate of the same type, so the transformed caller carries two comparisons and two trampolines. The pointer matches the worker and the other trampoline is unused, which is what the candidate table is for.
- The strict build of `host_indirect.c` now succeeds without a bounded site. Its `main.coro` compares the pointer and calls the probe coroutine, and the module exits 70 with no line after the call, which is the same shape the direct call has.
- `bash temp/coro-toy/run_indirect.sh` passes under the strict pipeline. The suspended leaf is dispatched and returns 21, and the plain target outside the candidate set takes the fallback and returns 15.
- Emscripten defines `__main_void` as an alias to `main`. Counting the alias as an address take made main a candidate of its own site and strict reported a cycle, so the address-taken scan now ignores alias users. The alias still points at the driver after the transform.
- `bash temp/fork-sigwait/run_all.sh` runs 54 scripts, 51 pass and 3 fail. The failures are the same environment gaps as r22, the browser probe needs vite, and the two JSPI probes need a node with `WebAssembly.Suspending`.
- A risk is that a site with a large candidate set becomes a linear comparison chain at every call, because the pass has no type based dispatch and every candidate is compared in module order.
- A second risk is an address the pass cannot see, for example a table a side module fills at run time. Such a pointer misses the candidate set, takes the fallback, and a fork inside that target records a request no turn performs.
- A third risk is that strict mode now builds a dispatchable site wherever it appears, including in a program that never calls `microkernel_run`. The frame is real, but a fork there still records a request no turn performs, the same as a direct call outside the kernel.

## Remaining gap to HardwareJS

The comparison uses the captured pages named below and the code in this tree. Each entry gives the state here, the contract the HardwareJS pages describe, and a priority for the work on em-x11. Priority one items bound every real X11 program, priority two items decide which libc paths work, and the rest can wait until a demo needs them.

- Heap across fork, priority one, bounded but not continuous. The kernel copies the libc static span and the arena from `__heap_base` to the break, one stride of 1 MiB per process, and a fork whose break is past the stride reports `ENOMEM` instead of starting a child. `temp/fork-heap/` measures a 32 KiB and a 768 KiB block crossing whole and a 1345712 byte break being refused. `temp/fork-grow/` measures a second property that the stride does not cover, the break is shared and cannot shrink, so a child that allocates after the fork starts at the parent break and its chunk header lands 16 bytes inside the parent block tail. Three things are open. The first is that shared break, which costs address space and puts one chunk header of one process inside another process range until the next restore. The second is the cost, because the copy walks the whole break at every switch and the stride costs 9 MiB of data segment in every module that carries the kernel. The third is the size, because no libX11 client has been built here to measure its break at the first fork. The HardwareJS fork copies the whole user memory of the address space, so the target is a per process memory with page ownership rather than one capped copy.
- exec loads a new image, priority one. This tree execs through a host path table of fourteen modules and an exec slot, with a 128 byte path, 1024 bytes of strings, 8 arguments and 8 environment entries. The HardwareJS `binfmt_wasm` path validates a wasm32 executable, maps the image, the stack and the argument and environment blocks, and keeps loader records for `dlopen` with a versioned `hwjs.abi` manifest. A shell, Python and Tk need to start programs and load objects from a filesystem, so this is the second bound on real programs.
- Address space and relocation, priority one. This tree runs every program at one base in one memory and copies the image at zero delta. HardwareJS keeps one user memory per address space, and its fork ABI carries relocation descriptors for a nonzero delta even though production fork still uses zero delta. Two programs at different bases and a memory that grows per process need that ABI.
- Process and resource limits, priority two. The kernel keeps 8 process entries, 8 exec slots, 4 file slots, pipes of 128 bytes, 5 signal numbers and 8 arguments. HardwareJS is bounded by Linux structures instead, with 129 CPUs and no fixed pipe size. Tk event loops and Python subprocesses will reach the process table limit first.
- Wait, process groups and `SIGCHLD`, priority two. This tree has `wait`, `waitpid` and `waitid` with a blocked parent, `WNOHANG`, `WUNTRACED`, `WCONTINUED` and `WNOWAIT`, slot reuse, stopped and continued children and an automatic `SIGCHLD` at every child event for a parent that installed a handler or blocked the signal. The signal is recorded whether or not the mask blocks it, so a blocked `SIGCHLD` stays in the pending mask until `sigprocmask` lifts the block and `sigpending` reads the bit back, or until `sigwait` takes it. Two exits collapse into one bit and two stop events of one child collapse into one, because the record is one instance per number. Process groups and sessions exist now, with `getpgrp`, `getpgid`, `setpgid`, `getsid`, `setsid`, a group target on `kill`, a negative pid on `waitpid` and `P_PGID` on `waitid`. What is still missing is the terminal side, a controlling terminal, a foreground group and the `SIGHUP` and `SIGCONT` an orphaned group gets. HardwareJS leaves all of it to the Linux process and signal code. A shell needs the terminal side next.
- Filesystem semantics, priority two. A name lives in an instance table of four files of 128 bytes, with no directory, permission, timestamp or persistence, and the path is matched exactly against the host table. HardwareJS serves a normal virtio-fs mount through FUSE, so Linux sees inodes, names, modes, ownership and byte ranges. X11 config files, Tk scripts, fonts and Python imports all need more than the table.
- Signals, priority two. Nine standard numbers and the real time range from 32 are modelled, delivery happens at a turn boundary, and the three argument handler form exists with a kernel owned frame instead of a `ucontext_t`. A pending signal is an instance with its sender, its code and its status, so `sigwait` takes the lowest pending number and `sigwaitinfo` and `sigtimedwait` fill a `siginfo_t` from the instance they return. A stop takes the target out of the run queue and a resume puts it back, and both leave a `SIGCHLD` event a parent takes with `WUNTRACED` or `WCONTINUED`. `SIGKILL` ends a target at the delivery point whatever state it is in, and the wait status of a signal death carries the number in the low byte so `WIFSIGNALED` and `WTERMSIG` read it. Real time numbers queue and standard numbers collapse, which is the split Linux makes. `sigtimedwait` measures its limit with the libc monotonic clock, the same reading poll and select use, and a build with the sleep hook waits for that limit on a host timer instead of spinning the wasm thread. HardwareJS routes Linux signal decisions over a signal ring and builds a real userspace frame on the owning Worker. Python handlers and `SIGWINCH` need that shape.
- Threads and shared memory, priority three. There is no `clone`, futex or user memory shared between processes, and every process has its own copied image. HardwareJS runs threads that share the user memory of an address space on a CPU pool. pthread based libraries and the Python runtime will need it.
- Preemption and machine control, priority three. A turn ends at a libc call, so a long computation cannot be preempted, and there is no safepoint, pause, resume or dispose. HardwareJS drives bounded slices, checks a pause word once per slice, and keeps a watchdog as a machine lifetime cap. A busy X client would hold the page without this.
- JSPI coexistence, priority four. One function uses either a copied frame or the engine stack, a fork under a JSPI park is refused, and two JSPI channels now park together in one instance, measured in the two channel section, with a shared stack budget and shared module state as the limits. HardwareJS has one continuation representation for park, resume, reify, fork and safepoint. The event loop line has to decide when one channel may start while another is parked, because the engine already allows it.
- ABI and provenance, priority four. Nothing binds a plugin build to a source revision, and there is no side module manifest or refusal path for a stale plugin. HardwareJS stamps the plugin with the checkout revision and refuses a stale, dirty or mismatched build. This matters for reproducible builds more than for runtime semantics.

The next action in this order is the break, which no save covers. Static span, arena and break all matched at the fork, so the three saves are not stale, and the allocator state is copied correctly. What does not exist is a per process break, because `sbrk` only grows and the runtime offers no way to rewind it. The next step is a per process heap bound that the allocator respects, for example a `sbrk` resource limit supplied by a linker flag or a kernel allocator that gives each process its own ranges, rather than a copy of one shared break. The break of a real client is the second number, and it needs a browser run or a third party build, neither of which works in this sandbox. The third priority one item is the exec image, because a shell, Python and Tk all start programs from a filesystem.

## Next steps

- Measure a larger candidate table. The dispatch is proven on two targets, and every candidate adds one comparison at each call. A table of ten or twenty targets shows whether the linear chain needs a switch or a type tag, and a probe can time the site.
- Report the candidate targets in the strict stop. A site that cannot be dispatched now stops with only its function name, and the candidate list is the missing part.
- Build a real machine context for the third handler argument once the ABI has one. The frame carries the two masks and the parked request, and a handler that reads a saved register or a program counter has nothing to read, so `setcontext` from a handler stays outside the model.
- Give a process entry a run generation, so `microkernel_init` can tell a handler table registered in the ramp from the table a finished run left behind. The accept host runs several programs in one instance and the waitid case has to reset `SIGCHLD` itself.
- Model a controlling terminal and a foreground group, so `tcsetpgrp`, `SIGTTIN`, `SIGTTOU` and `SIGHUP` to an orphaned group mean what a shell expects. Groups and sessions exist today and the terminal side does not.
- Extend the transform to struct and vector returns and to invokes if the real code needs them.
- Give each process its own break. The three saves match and `sbrk` only grows, so the shared break is the remaining difference from a real fork. Try `-sMAXIMUM_MEMORY` or a heap limit applied per process first, because both are linker level and keep the plugin only restriction. If neither can bound one process, the kernel needs its own allocator over per process ranges.
- Run the remaining Layer 1 demos through the same headless check, so a fork regression in `libX11.a` fails a script instead of a screenshot review.
- Move the fork client under an Xt translation that starts a grab, so a parked process holds the pointer across the fork.
- Exercise a real program that calls `fork` and `execve`, such as a small shell, to see which libc process paths still assume a single address space. The shell now runs eight lines, up to seven program stages out at once, an eighth fork that the process table refuses, a nested exec that keeps the pipe, a nested program that uses the file its parent opened, a nested program that opens names from two levels up while a program at the same depth cannot, both directions of the relay queue and a redirection, so the next step there is a program below the leaf that reads the leaf's private name.
- The next step on the chain is a fifth instance below the deep program, where a name is renamed by the leaf after the deep program has already resolved it, so the lookup and the descriptor have to disagree on purpose. The fourth layer now covers a rename in the middle of the chain, a name created in the lowest table and a write that travels two execs up, so the remaining gap is a program that keeps a name after its creator is gone.
- More than eight pipes, which would need a wider mask than one byte per direction.
- Three signals in one answer, which has room for two.
- Move the sleep hook into the embedding the browser side uses. `MICROKERNEL_HOST_SLEEP` is wired for the accept build through `Atomics.wait`, and a browser main thread cannot block that way, so the real host has to run the instance in a worker, or arm a timer and notify the cell from the event loop. A wake that arrives while the thread sleeps also waits for the timer unless the embedder notifies the cell, which is the second half of the same work.
- Widen the modelled signal set past the nine numbers a demo needs. `SIGWINCH`, `SIGINT` and the terminal numbers have no handler path yet, and `SIGKILL` now ends a child while a group stop still arrives as one event per child.
- Build the path table from the fetched third party tree or a MEMFS image instead of a hand written map, and add a shebang and interpreter step.
- Pass the parent runtime environment through the exec call instead of the demo vectors, and size the kernel argument buffers against the real image budget.
- Move the libc copy from a fixed span and a capped arena to a real per process memory bound, so a large allocation also crosses the fork as private bytes.
- Replace the zero delta image swap with two memories or two module instances if processes must run at different bases. A single memory with one code base rules out nonzero delta execution.
- Give `forkable_drive_frame` the same shadow stack as the kernel, so a direct driver call can also park a fork instead of resuming past it.
- Decide how much of the indirect call problem can be recovered. A type based table could be rewritten to a dispatch stub that returns a parked child handle, but the caller still cannot suspend without a known call site shape.
- Keep the final link on `emcc` once libc is involved, because `wasm-ld` cannot resolve libc symbols, and keep `wasm-ld` for the tests that do not use libc.
- Keep `emcc -fpass-plugin` for per translation unit diagnostics only. The real transform belongs in the bitcode driver, and both plugins must be rebuilt per toolchain pair.
- Test two parked activations in a browser runtime. Node already shows two and eight parked activations in the two channel section, while the browser side is untested. A thread-local swap around the four JSPI events is still a prototype, and the shared `context_owner` reading shows why the swap is needed.
- Keep the one-mechanism-per-function rule. A function either uses explicit coroutine frames or JSPI, never both, so its continuation representation stays copyable or opaque but not mixed.
