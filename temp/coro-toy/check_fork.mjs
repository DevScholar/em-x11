import { readFile } from "node:fs/promises";

const wasmPath = process.argv[2];
const bytes = await readFile(wasmPath);
const { instance } = await WebAssembly.instantiate(bytes, {});
const wasm = instance.exports;

const parentExit = wasm.forkable_run(10);
const childExit = wasm.forkable_kernel_exit(2);
const grandchildExit = wasm.forkable_kernel_exit(3);
const parentFrames = wasm.forkable_kernel_frames(1);
const childFrames = wasm.forkable_kernel_frames(2);
const grandchildFrames = wasm.forkable_kernel_frames(3);
const parentWalk = wasm.forkable_kernel_walk(1);
const childWalk = wasm.forkable_kernel_walk(2);
const grandchildWalk = wasm.forkable_kernel_walk(3);
const privateRegions = wasm.forkable_kernel_private_regions();
const privateSize = wasm.forkable_kernel_private_size();
const privateOverflow = wasm.forkable_kernel_debug_overflow();
const parentDepth = wasm.forkable_kernel_max_depth(1);
const childDepth = wasm.forkable_kernel_max_depth(2);

console.log(`parent exit ${parentExit}`);
console.log(`child exit ${childExit}`);
console.log(`grandchild exit ${grandchildExit}`);
console.log(`frame counts ${parentFrames} ${childFrames} ${grandchildFrames}`);
console.log(`walk counts ${parentWalk} ${childWalk} ${grandchildWalk}`);
console.log(`shadow stack depth ${parentDepth} ${childDepth}`);
console.log(`private regions ${privateRegions} bytes ${privateSize} overflow ${privateOverflow}`);
console.log(`debug requests ${wasm.forkable_kernel_debug_requests()} pending ${wasm.forkable_kernel_debug_pending()}`);

// A shared process_counter would give 23 30 29, because the child would read
// the value the parent left behind. Separate copies give 23 25 31.
if (parentExit !== 23 || childExit !== 25 || grandchildExit !== 31) {
  console.error("FAIL unexpected exit codes");
  process.exit(1);
}
if (parentFrames !== 2 || childFrames !== 2 || grandchildFrames !== 2) {
  console.error("FAIL frame registration survived the image copies");
  process.exit(1);
}
if (parentWalk !== 2 || childWalk !== 2 || grandchildWalk !== 2) {
  console.error("FAIL frame list traversal after the image copies");
  process.exit(1);
}
if (privateRegions < 1 || privateSize < 4 || privateOverflow !== 0) {
  console.error("FAIL the global data region was not captured");
  process.exit(1);
}
if (parentDepth !== 2 || childDepth !== 2) {
  console.error("FAIL the kernel did not schedule the parent and the helper");
  process.exit(1);
}
console.log("PASS three processes returned with separate heap and separate globals");
