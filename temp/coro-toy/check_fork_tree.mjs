import { readFile } from "node:fs/promises";

const wasmPath = process.argv[2];
const { instance } = await WebAssembly.instantiate(await readFile(wasmPath), {});
const wasm = instance.exports;

const parentExit = wasm.forkable_run(5);
const childExit = wasm.forkable_kernel_exit(2);
const parentDepth = wasm.forkable_kernel_max_depth(1);
const childDepth = wasm.forkable_kernel_max_depth(2);
const depthOverflow = wasm.forkable_kernel_debug_depth();

console.log(`parent exit ${parentExit}`);
console.log(`child exit ${childExit}`);
console.log(`shadow stack depth ${parentDepth} ${childDepth}`);
console.log(`depth overflow ${depthOverflow}`);

// leaf adds 1 or 2 plus the counter, middle adds 10, main adds 100.
// A fork that never reached the kernel would leave one process and exit 124.
if (parentExit !== 122 || childExit !== 124) {
  console.error("FAIL the fork inside a nested frame did not return twice");
  process.exit(1);
}
if (parentDepth !== 3 || childDepth !== 3) {
  console.error("FAIL the kernel did not schedule three frames");
  process.exit(1);
}
if (depthOverflow !== 0) {
  console.error("FAIL the shadow stack overflowed");
  process.exit(1);
}
console.log("PASS a fork three frames deep returns to both processes");
