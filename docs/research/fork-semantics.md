# Fork semantics research

Research date 2026-12-15. Work is on a local branch, nothing pushed.

The question is whether HardwareJS style fork support can be added to a stock Emscripten toolchain through an out-of-tree LLVM pass plugin, without editing or rebuilding Emscripten, and without mixing coroutine continuations and JSPI inside one function.

## Saved sources

The public pages were fetched with curl and are stored under `docs/research/sources/`. Playwright was installed as a fallback but no page needed it.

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

HardwareJS does not implement fork inside Emscripten. The toolchain page is explicit that the shipped system does not use Emscripten, Binaryen, Asyncify, or JSPI. It uses a pinned brintOS LLVM 22 fork, a custom linker driver named `wasmld`, and an out-of-tree whole-module pass named `HwjsCoroutinize`.

The build keeps LLVM bitcode until the end. Clang compiles each source file to bitcode, `llvm-link` merges the application, runtime and libc closure, the pass runs once over the merged module, and `wasm-ld` emits the final wasm. The merged view is required because the pass follows suspension reachability through direct and indirect calls.

Suspension is published as a call graph property. `HWJS_SUSPENDS` marks a function as possibly suspending and seeds a transitive transformation wave. Callers that can stay live over a park must be transformed too. `HWJS_NATIVE` is a reviewed carve-out. Shapes the pass cannot prove safe stop the link with a reason attached.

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

The current fiber is kept in a wasm global named `__jspi_cur_fiber`, which the source notes is per instance and therefore per thread. Without `REENTRANT_JSPI` all fibers share the module shadow stack. With it, every promising activation gets its own allocated shadow stack and the stack pointer and limits are switched at the four events.

The thread-local problem appears when a JSPI suspension is confused with a thread switch. Cloudflare and Tokio documented it during the Emscripten target work. Tokio tracks its runtime context in a thread local, but a JSPI stack switch is not a thread switch, so a suspended stack and a newly entered stack share the same thread-local runtime context. The old context still believes it is entered, and a new wasm call panics as a nested runtime. Their fix is to swap the thread-local context on every enter, exit, suspend and resume. They describe the result as cooperative time-multiplexed threading, where each suspended stack carries its own runtime context.

The current wasm-bindgen Tokio integration takes a narrower route. The guide says the runtime stays entered on the thread while its activation is parked, so only one such invocation can be in flight. A second `jspi, experimental_tokio` export called before the first settles panics as a nested runtime.

For fork this is the important part. Any state that a process expects to be private, including libc thread locals, errno, the Tokio runtime context and language runtime state, has to travel with the copied continuation. A wasm global or a JS side table is shared by parent and child and cannot represent two live processes. HardwareJS avoids this by making the continuation and its frame data ordinary linear memory, then copying the address space.

## Minimal verification

The probe plugin is in `temp/llvm-pass-probe/`. `hwjs_probe_pass.cpp` is a real LLVM `ModulePass`. It prints the module identifier, the function count and each function name, and registers itself through `registerPipelineStartEPCallback` so it runs without a custom pass pipeline argument. `empty_plugin.c` is a smaller probe that uses no LLVM headers and only verifies the loader and registration callback.

Build and run:

```sh
source /workspace/emsdk/emsdk_env.sh
cd temp/llvm-pass-probe
bash build_pass.sh
emcc -fpass-plugin=$PWD/hwjs_probe.so -O1 hello.c hello2.c -o /tmp/probe.html
```

Observed output:

```text
[hwjs-probe] module hello.c functions 2
[hwjs-probe] def add
[hwjs-probe] def main
[hwjs-probe] module hello2.c functions 1
[hwjs-probe] def multiply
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
opt --load-pass-plugin=hwjs_link_pass.so --passes=hwjs-rewrite merged.bc -o rewritten.ll
wasm-ld --no-entry --export-all rewritten.ll -o final.wasm
node check.mjs final.wasm
```

Observed output.

```text
[hwjs-link] module .../merged.bc functions 2
[hwjs-link] def child_value
[hwjs-link] def entry
exported child_value() = 42
exported entry() = 43
PASS the linked pass rewrote the merged module
```

Two version problems appeared while building this driver.

- The release `lld`, `wasm-ld` and `ld.lld` from LLVM 23.1.0 link against libicu 70. This host ships libicu 76 and no package manager access for a matching install. Pointing the soname at 76 fails on the versioned symbol `UCNV_FROM_U_CALLBACK_STOP_70`. The pipeline uses the Emscripten `wasm-ld` from LLVM 23.0.0git instead, which accepted the textual IR produced by the 23.1.0 `opt`.
- The release `opt` is built against libstdc++ while the Emscripten clang is built against libc++. A plugin that registers any callback through `PassBuilder` crosses a `std::function` boundary, so the plugin must use the same C++ runtime as the host binary. The link stage plugin links against libstdc++ headers extracted from a Debian package, the compile stage probe links against libc++. Using the wrong runtime crashes inside `free` during plugin registration. That means the compile stage and the link stage need separate plugin builds even for the same LLVM version.

The load time is another constraint. A plugin built from the 23.0.0git headers and loaded into the 23.1.0 `opt` registers without a diagnostic and then its pipeline callback never runs. A plugin built from the 23.1.0 headers and loaded into the 23.0.0git clang aborts with `LLVM ERROR: out of memory`. Neither combination is usable.

## Coroutine toy

`temp/coro-toy/` measures how much of `HwjsCoroutinize` stock LLVM 23 can support. The baseline is a plain C++20 coroutine compiled by emcc. Pass version 0.2 handles any number of suspend points in structured control flow, propagates suspension over the direct call graph, reports indirect sites it cannot transform, and keeps the result and done state inside the coroutine frame.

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

The pass analyses the merged module in four steps. A function that calls `hwjs_suspend` is a marker function. A function that calls a marker function is suspendable too, and this propagates over direct calls to a fixed point. The address taken set is every defined function used as a value, not as a call target. An indirect call is resolved by function type over that set. If a possible target is suspendable, the site is recorded.

The transform runs in reverse call order so callees are lowered before their callers. For each suspendable function the pass moves the body into `<name>.coro`, adds a promise of type `{i32 done, i32 result, ptr child, ptr next}` and the usual `coro.id`, `coro.size`, `coro.begin` prologue. Every marker call is replaced by `coro.save` and `coro.suspend` with a switch, which works in loops and branches. Every direct call to a suspendable callee creates the child frame, stores the handle in the caller promise and parks. The caller resumes only after the child reports done, and then reads the finished result from the child promise. Every return stores its value through a phi into the promise and joins a single cleanup block with a fallthrough `coro.end`. The original function is rebuilt as a driver with the original signature, and the driver calls `hwjs_drive_frame`, which walks the frame tree.

The promise lives in the frame. The driver reads `coro.promise` and `CoroSplit` lowers it to a frame offset, which is 8 with promise alignment 4. The frame for the single marker test is 24 bytes, the resume entry at offset 0, the destroy entry at offset 4, the promise at offset 8, the spilled local at offset 16 and the resume index at offset 20. No module global holds result or done state any more.

`run_transform.sh` covers the simple case where `toy_entry` calls `toy_leaf`, which has the marker. Both functions become coroutines and `toy_entry` reaches `toy_leaf` through a child frame. Observed output.

```text
[hwjs-coro] driver toy_leaf
[hwjs-coro] prepared toy_leaf
[hwjs-coro] driver toy_entry
[hwjs-coro] prepared toy_entry
[hwjs-coro] summary 2 suspendable functions
toy_entry(20) = 63
toy_entry(1) = 6
emcc linked toy_entry(20) = 63
PASS the transformed module links through the stock emcc driver
```

`run_shapes.sh` covers two markers in one straight line block, a marker inside a loop with a phi and a back edge, a function with three returns where only one suspends, and a function with no marker that calls a suspendable function. All six functions in the test are transformed. Observed output.

```text
[hwjs-coro] prepared two_points
[hwjs-coro] prepared in_loop
[hwjs-coro] prepared branchy
[hwjs-coro] prepared chain
[hwjs-coro] prepared run_shapes
[hwjs-coro] summary 7 suspendable functions
run_shapes(5) = 112
PASS multi suspend, loops, branches and propagation all agree
```

`run_indirect.sh` covers a function pointer table whose entries are a marker function and a plain function. The file is built twice. The strict pipeline `hwjs-coroutinize` stops with a reason.

```text
[hwjs-coro] bounded indirect_entry reason indirect call may reach suspendable table_leaf
LLVM ERROR: hwjs: an indirect call may reach a suspendable function. Rebuild with hwjs-coroutinize-bounded to run the callee to completion
```

The bounded pipeline `hwjs-coroutinize-bounded` keeps the indirect call as it is, calls the driver of the target, and finishes the call synchronously.

```text
[hwjs-coro] summary 2 suspendable functions
indirect_entry(10, 0) = 21
indirect_entry(10, 1) = 15
indirect_direct(10) = 21
PASS bounded indirect calls and direct trampolines agree
```

The module also carries a summary of the wave so a later link step or runtime can read the set without redoing the analysis. `hwjs_suspendable_table` is an array of driver pointers, `hwjs_suspendable_flags` carries one word per entry, and `hwjs_suspendable_count` is the length. The flag bits are 1 for a direct marker, 2 for an address taken function and 4 for a function that became suspendable through a caller. The three globals are kept through `llvm.used`, and a `!hwjs.suspendable` named metadata node carries the names.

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

The exit protocol is a per process control block outside the process image. `hwjs_fork` is rewritten by the pass into a request call, a suspend, and a result read after the resume.

```text
call void @hwjs_kernel_request_fork()
%save = call token @llvm.coro.save(ptr %handle)
%state = call i8 @llvm.coro.suspend(token %save, i1 false)
switch i8 %state, label %exit [ i8 0, label %fork.resume
                                i8 1, label %exit ]
fork.resume:
%pid = call i32 @hwjs_kernel_fork_result()
```

The parent parks, the kernel copies the whole active image into a child slot at the same base, sets the parent result to the child pid and the child result to zero, and enqueues both. Since the copy happens after the parent has parked, the child resumes at the `fork.resume` block with the same frame bytes. Only the kernel control block differs, so the same call returns the child pid in the parent and zero in the child. A process exits when its root frame completes. The exit code is read from the root promise and stored in the control block, and `hwjs_kernel_exit(pid)` returns it after the run.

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
[hwjs-coro] summary 3 suspendable functions
PASS no resume function drives another frame
parent exit 122
child exit 124
shadow stack depth 3 3
depth overflow 0
PASS a fork three frames deep returns to both processes
```

The numbers come from a counter that starts at 5. The parent adds 1 in the leaf, the child adds 2, then `middle` adds 10 and `process_main` adds 100. One process with a lost fork would give a single exit of 124, so two exits with 122 and 124 show that the fork reached the kernel from the deepest frame. A text check in the same script confirms that no `.resume` function calls `llvm.coro.resume`, which is what it means for the tree to be off the wasm stack.

A directly called suspendable function has no kernel, so its driver calls the emitted `hwjs_drive_frame`. That helper resumes the top handle, drives a parked child before resuming the parent and loops until the frame reports done. It recurses, so in the driver path the tree depth still costs wasm stack. The kernel path does not recurse.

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

The numbers are the address space evidence. The shared int is 11 after the helper. The parent adds 1, the child adds 2 and the grandchild adds 3, so the same pointer address holds 12, 13 and 16 in the three processes. The file scope counter starts at 10, and the same three processes add 1, 2 and 3 to their own copy, which gives 11, 12 and 15. Each exit code is the heap value plus the counter, so 23, 25 and 31 carry both halves of the address space. The frame registry lives in the first bytes of every image, so a copied image carries the same two frames. `hwjs_kernel_frames` reads the header count and `hwjs_kernel_walk` walks the promise list, and both report two for every process.

Frames are registered by the pass. The prologue calls `hwjs_register_frame`, which links the frame into an image local list through a `next` field in the promise. When a caller creates a child frame, the child handle is stored in a `child` field in the caller promise instead of an anonymous spill slot, so a relocation pass can find it at a known offset. The kernel never reads the frame layout itself. It calls `hwjs_frame_promise`, `hwjs_frame_resume`, `hwjs_frame_done`, `hwjs_frame_result` and `hwjs_frame_child`, which the pass emits and lowers with `coro.promise` and `coro.resume`.

All copies are at zero delta. The active image, every saved image and every frame occupy the same addresses, so no pointer inside a frame or a registry link needs relocation. This is the same shortcut the brintOS article describes for production fork. A nonzero delta copy cannot be executed in a stock single memory module, because the compiled code addresses frames at one base. Running a child at a different base would need base relative addressing or a second memory and a second module instance. The `child` and `next` promise fields are the fixed slots a future relocation pass would use, but this increment does not run at a nonzero delta.

The image was the heap only in the first version, so an ordinary C global lived in the data segment outside it and a parent and a child shared it without any visible sign. The pass now lists every mutable global it can see in a descriptor table, and the kernel copies those byte ranges with the image.

```text
@process_counter = internal global i32 5, section "hwjs_private"
@hwjs.private.regions = constant [1 x { ptr, i32 }] [{ ptr, i32 } { ptr @process_counter, i32 4 }]
@hwjs_private_regions = constant ptr @hwjs.private.regions, align 4
@hwjs_private_region_count = constant i32 1, align 4
```

The linker resolves the table, so the kernel never needs the data layout. It reads the address and the size of each global, and two small loops copy the bytes into the process slot at every switch and back out at every load. `kernel.c` marks its own mutable globals with `__attribute__((section("hwjs_shared")))`, and the pass skips that section, constants, declarations and `__stack_pointer`. Everything else changes per process. The linker puts the program globals in a `hwjs_private` data segment and the kernel state in a `hwjs_shared` segment, so the split is visible in the module.

`fork_program.c` now sets a plain file scope `static int process_counter` and adds 1, 2 and 3 in the parent, the child and the grandchild. The exit codes become 23, 25 and 31, which is the same heap arithmetic as before plus a global that starts at 10 in each process. Running the same program with the two copy calls removed in a scratch copy gives 25, 29 and 32, because the child then reads what the parent left behind. The exit codes therefore tell a shared global apart from a copied one.

The final link is a separate question. `wasm-ld` rejects any transformed module that calls libc, because `strlen` stays undefined in bitcode. `emcc` links the transformed bitcode and brings libc in afterwards, and it never sees the suspend points. `fork_libc.c` suspends inside a function that calls `strlen`, and the run gives parent 7 and child 8 with one private region of 4 bytes, so a real libc call and a suspend point can share one function.

Libc state is the second half of the address space. Its globals are linked after the pass, so no descriptor covers them, and its malloc arena lives above `__heap_base` in plain linear memory. The kernel copies both anyway. The static span runs from the lowest mutable program global to `__heap_base`, minus the shared section, and the arena runs from `__heap_base` to the current `sbrk` break. Both bounds come from linker symbols, so the kernel never knows a libc layout.

```text
static span   [min(private region), __heap_base) minus hwjs_shared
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

- The libc arena copy is capped at 16 KiB and the static span at 8 KiB. A process that allocates past the cap keeps the region above its own break shared with every other process.
- The span starts at the lowest mutable program global, which the linker places before the libc statics because the program object precedes the archive. A program with no mutable global in the data section would move that start.
- The scheduler is cooperative and single threaded. Only one process runs at a time and a process switches only at a suspend.
- The image size is fixed at 64 KiB, the process table has eight slots and the shadow stack holds sixteen frames.
- The exit code is a single i32 per process. Status and file descriptor tables are placeholders.
- The kernel assumes the promise sits at frame offset 8. The helpers isolate the kernel from it, but the pass and the kernel still share the promise layout by hand.
- A global that must be shared has to sit in `hwjs_shared`. The default is per process, so shared kernel state needs the attribute.
- A fork reached from `hwjs_drive_frame` does not fork, because the driver path has no kernel. The walk resumes the frame and the `fork.resume` block sees the default result of zero.

## Toolchain integration

The pass moved out of `temp/` into `tools/fork-pass/`, next to `kernel.c` and `build_pass.sh`. `cmake/em_x11_fork_pass.cmake` adds the `EM_X11_FORK_PASS` option, off by default, and one function that turns named sources into a transformed object.

```cmake
include(em_x11_fork_pass)
em_x11_add_fork_source(fork-hello
    ${CMAKE_CURRENT_SOURCE_DIR}/fork_program.c
    ${EM_X11_FORK_KERNEL})
```

The function compiles each source with `emcc -emit-llvm -c`, links them into one module with `llvm-link`, runs `opt` with the plugin, and compiles the result back to an object that the stock target link picks up. The kernel has to be in that module, because the pass derives the private and shared sections from the module it sees. Two cache variables carry the tool paths, `EM_X11_FORK_PLUGIN` and `EM_X11_FORK_OPT`, and the function stops with a message when either is missing. A normal build never evaluates any of this.

`examples/fork-hello/` is the reference target. `fork_program.c` holds the fork client, `hello.c` is the window, and `main` forks before it opens the display and shows both exit codes in the title and the drawing. The target uses the same `em_x11_finalize_demo` call as every other demo, so the pass and `emcc` share one link step.

The full project now builds this target. Three things had to be fixed first, and all three are in the tree.

- `scripts/em-x11-pkg-config` was not executable, so `configure` refused it as `PKG_CONFIG`. It is now mode 755.
- `scripts/fetch-third-party.sh` demanded bison. Every package here ships its generated parser, twm with `gram.c`, `gram.h` and `lex.c`, so the check is gone. twm still reports `configure: error: yacc not found` and falls back to `config.h` from `config.h.in`, which is what the fallback path was written for.
- The sandbox has no host C compiler and no `make`. A venv install of `ziglang` gives `zig cc`, wrapped as a script named `cc` on `PATH`, solely for the host-side `makestrs` build inside the libXt fetch step. `CMAKE_GENERATOR=Ninja` covers the second gap, because the port builds its own copy of the project without passing a generator.

```sh
python3 -m venv /workspace/zig-venv && /workspace/zig-venv/bin/pip install ziglang
printf '#!/usr/bin/env bash\nexec /workspace/zig-venv/lib/python3.13/site-packages/ziglang/zig cc "$@"\n' \
    > /workspace/host-cc/cc && chmod +x /workspace/host-cc/cc
export PATH=/workspace/host-cc:$PATH
export CMAKE_GENERATOR=Ninja
bash scripts/fetch-third-party.sh
emcmake cmake -S . -B build -G Ninja -DEM_X11_FORK_PASS=ON \
    -DEM_X11_FORK_OPT=/workspace/llvm23-release/bin/opt
cmake --build build --target fork-hello
```

The fetch ran for about twenty minutes, mesa-demos included, and every package landed under `ignored-area/third-party/`. The build then went through the X11 libraries, `libX11.a`, and the demo link. The pass ran on the target sources, which `build/examples/fork-hello/fork-hello.forkpass/` shows with `fork_program.bc`, `kernel.bc`, `merged.bc`, `transformed.bc` and the final object. The transformed module has `process_main`, `process_main.coro` and its `resume`, `destroy` and `cleanup` bodies, sixteen `fork.resume` references and two `hwjs_kernel_run` references.

The stock demo targets are built for `web,worker`, so the project binary does not run under Node. The same object, linked once more with `-sENVIRONMENT=node` and the same port flags, runs and prints the fork pair.

```text
fork-hello: parent 12 child 11
main returned 0
```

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

One bug came out of this shape. A fork that is the first suspend point of a function runs `hwjs_kernel_request_fork` during the ramp, before the kernel starts, and the per turn reset of the flag threw the request away. The kernel now checks the flag before resuming a frame, so a pending fork from the ramp is copied before the frame runs again. The toy demos never hit this, because their first suspend was always a marker or a callee call.

## Frame suspension and JSPI

One function uses either copied frames or JSPI, never both. A frame park saves a live frame into the image and returns to the kernel, while a JSPI park unwinds the whole wasm stack and hands control back to the JavaScript event loop. The two cannot share one activation, so the pass now refuses the mix instead of producing a module that fails at run time.

The pass treats `emscripten_sleep` and `emscripten_yield` as JSPI calls, counts them in its summary line, and stops the build when a suspendable function contains one or calls one directly.

```text
[hwjs-coro] summary 1 suspendable functions 1 jspi functions
```

`temp/fork-jspi/` holds the minimal case. `coexist.c` has `process_main`, which forks, and `jspi_count`, which sleeps three times. The host calls `jspi_count` before the fork and again after it, so the kernel copies its images in a module that already parked through a suspending import.

```sh
bash temp/fork-jspi/run_coexist.sh
```

```text
[hwjs-coro] summary 1 suspendable functions 1 jspi functions
PASS only the fork function became a coroutine
jspi before fork 5
fork parent 12 child 11
jspi after fork 23
PASS frame suspension and JSPI ran in one instance
PASS a function with both mechanisms stops the pass
```

The three checks read the module, not just the output. `process_main.coro` exists with a `coro.begin` frame, the `jspi_count` body has no `coro.*` intrinsic at all and still calls `emscripten_sleep`, and `mixed.c`, which calls both `hwjs_suspend` and `emscripten_sleep` in one function, stops `opt` with

```text
hwjs: function mixed_mechanisms mixes frame suspension with JSPI, pick one mechanism
```

Node needs `--experimental-wasm-jspi` for this, so the script points at the Node that ships with emsdk rather than the system one.

`fork-hello` carries both paths in the real demo. `hello.c` gained a `emscripten_sleep(30)` after the fork and draws a second line when it resumes. That file is compiled by the ordinary rule and never enters the pass module, so `main` keeps JSPI as its only mechanism, and the pass module itself has no `emscripten_sleep` call at all, which `grep -c emscripten_sleep transformed.bc` confirms with zero. The linked module carries both, which the glue shows with one `new WebAssembly.Suspending` and one `WebAssembly.promising`.

```text
glue suspending true promising true
console log: fork-hello: parent 12 child 11
drawn text
parent exit 12   child exit 11
after jspi sleep
PASS fork frames and JSPI shared one module in the browser
```

The limit is interleaving. A JSPI suspension unwinds the stack, so no kernel turn can run while it is pending, and a fork cannot be requested from a frame that is parked under JSPI. The two mechanisms take turns in one instance, they do not overlap, and the demo orders them that way.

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

Not reproduced.

- Parking through an indirect call. A table dispatch cannot stop the caller without knowing the target.
- Suspension through recursive call cycles. Bounded mode drives the back edge instead.
- A fork under `hwjs_drive_frame`. The driver path has no kernel to copy the image.
- A fork requested from a frame that is parked under a JSPI suspension. JSPI unwinds the instance stack, so the two mechanisms take turns instead of overlapping.
- Frame relocation descriptors and running a process at a nonzero delta.
- Per process libc state beyond the copied span and arena cap. A large allocation, a file descriptor table or a thread local outside the span still crosses the fork.
- Coordination with JSPI at the boundary, including the rule that one function uses either a copied frame or the engine stack.
- Shapes outside the toy subset, such as return types other than i32, invokes and exception handling.

## Failure points

- Stock Emscripten 5.0.3 has no JSPI lifecycle hooks and its Binaryen 128 has no `--jspi-hooks` pass. The hook protocol exists only in the patched 6.0.10 frontend plus custom Binaryen 132, or in wasm-bindgen's walrus implementation.
- A plugin built against LLVM 23.1.0 release headers does not work with the 23.0.0git clang. With exact commit headers the pass loads and runs, but with the minor release headers it aborts with `LLVM ERROR: out of memory`. The reverse also fails in a quieter way. A plugin built from 23.0.0git headers loads into the 23.1.0 `opt` and its pipeline callback never fires. Header version skew is not survivable in either direction.
- The plugin must also match the C++ runtime of the host binary. The Emscripten clang uses libc++ with ABI namespace `__2`, the release `opt` uses libstdc++. A mismatch crashes inside `free` while registering the callbacks.
- `-fpass-plugin` instruments the compile stage only. A whole-module fork pass needs a custom bitcode link pipeline.
- JSPI cannot duplicate a suspended stack. The engine API is one-shot by design. A fork built on JSPI alone either re-executes the child or copies memory without a live continuation.
- Copying a continuation requires every pointer in the frame to be relocatable or the copy to happen at zero delta. HardwareJS has descriptors for the stronger case but production fork currently relies on zero delta.
- Per-fiber thread locals and runtime contexts must be copied with the continuation. Sharing wasm globals or JS tables between parent and child silently couples the two processes.
- The fork primitive copies the libc static span and the arena up to the current break, but not a larger or later allocation. The arena cap is 16 KiB.
- The libc span starts at the lowest mutable program global. A program whose first mutable global sits in the `.bss` output section would leave libc data below the copy.
- `wasm-ld` fails on any transformed module that calls libc with `undefined symbol: strlen`. The final link has to go through `emcc`, which brings libc in as bitcode after the pass has run.
- The driver path of `hwjs_drive_frame` recurses once per tree level, so a deep tree costs wasm stack there. Only the kernel path has a shadow stack.
- The browser check runs headless Chromium with the software renderer. It proves the canvas content, not a visible desktop session, and the demo has no controls to exercise.

## Next steps

- Run the remaining Layer 1 demos through the same headless check, so a fork regression in `libX11.a` fails a script instead of a screenshot review.
- Move the fork client onto an X11 path that itself suspends through JSPI, so a fork point and a JSPI park sit in one call chain rather than in two functions that take turns.
- Move the libc copy from a fixed span and a capped arena to a real per process memory bound, so a large allocation also crosses the fork as private bytes.
- Replace the zero delta image swap with two memories or two module instances if processes must run at different bases. A single memory with one code base rules out nonzero delta execution.
- Give `hwjs_drive_frame` the same shadow stack as the kernel, so a direct driver call can also park a fork instead of resuming past it.
- Decide how much of the indirect call problem can be recovered. A type based table could be rewritten to a dispatch stub that returns a parked child handle, but the caller still cannot suspend without a known call site shape.
- Extend the transform to return types other than i32 and to invokes if the real code needs them.
- Keep the final link on `emcc` once libc is involved, because `wasm-ld` cannot resolve libc symbols, and keep `wasm-ld` for the tests that do not use libc.
- Keep `emcc -fpass-plugin` for per translation unit diagnostics only. The real transform belongs in the bitcode driver, and both plugins must be rebuilt per toolchain pair.
- Prototype a thread-local swap around the four JSPI events and test two parked activations in one instance, to confirm the Cloudflare and Tokio observation on the current browser runtime.
- Keep the one-mechanism-per-function rule. A function either uses explicit coroutine frames or JSPI, never both, so its continuation representation stays copyable or opaque but not mixed.
