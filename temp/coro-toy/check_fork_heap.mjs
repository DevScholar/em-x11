import { readFile } from "node:fs/promises";

const wasmPath = process.argv[2];
const stub = () => 0;
const imports = {
  wasi_snapshot_preview1: {
    clock_time_get: stub,
    fd_fdstat_get: stub,
    fd_write: stub,
    fd_read: stub,
    fd_close: stub,
    fd_seek: stub,
    proc_exit: () => {
      throw new Error("proc_exit");
    },
  },
  env: {
    _Unwind_RaiseException: () => {
      throw new Error("unwind");
    },
  },
};

const { instance } = await WebAssembly.instantiate(await readFile(wasmPath), imports);
const wasm = instance.exports;

const parentExit = wasm.forkable_run(0);
const childExit = wasm.forkable_kernel_exit(2);

const parts = (code) => ({
  errno: Math.floor(code / 1000) % 10,
  drawn: Math.floor(code / 100) % 10,
  offset: Math.floor(code / 10) % 10,
  block: code % 10,
});

const parent = parts(parentExit);
const child = parts(childExit);
console.log(`parent exit ${parentExit} errno ${parent.errno} rand ${parent.drawn} offset ${parent.offset} block ${parent.block}`);
console.log(`child exit ${childExit} errno ${child.errno} rand ${child.drawn} offset ${child.offset} block ${child.block}`);
console.log(`libc mode ${wasm.forkable_kernel_libc_mode()} static bytes ${wasm.forkable_kernel_static_bytes()} arena bytes ${wasm.forkable_kernel_arena_bytes()} overflow ${wasm.forkable_kernel_libc_overflow()}`);

if (wasm.forkable_kernel_libc_mode() !== 1 || wasm.forkable_kernel_static_bytes() < 4) {
  console.error("FAIL the kernel did not switch to the libc data span");
  process.exit(1);
}
if (wasm.forkable_kernel_arena_bytes() < 16) {
  console.error("FAIL the malloc arena was not captured");
  process.exit(1);
}
if (parent.errno !== 3 || child.errno !== 2) {
  console.error("FAIL errno is shared between the processes");
  process.exit(1);
}
if (parent.drawn !== child.drawn) {
  console.error("FAIL the rand seed is shared between the processes");
  process.exit(1);
}
if (parent.offset !== child.offset) {
  console.error("FAIL the malloc cursor is shared between the processes");
  process.exit(1);
}
if (parent.block !== 1 || child.block !== 2) {
  console.error("FAIL the block allocated before the fork is shared");
  process.exit(1);
}
console.log("PASS libc globals and the malloc arena belong to one process");
