import { readFile } from "node:fs/promises";

const wasmPath = process.argv[2];
const bytes = await readFile(wasmPath);
const { instance } = await WebAssembly.instantiate(bytes, {});
const wasm = instance.exports;

const parentExit = wasm.microkernel_state_run(0);
const childExit = wasm.microkernel_exit(2);
const privateRegions = wasm.microkernel_private_regions();
const privateSize = wasm.microkernel_private_size();

console.log(`parent exit ${parentExit}`);
console.log(`child exit ${childExit}`);
console.log(`private regions ${privateRegions} bytes ${privateSize}`);

// measure returns the libc strlen result 6. The child adds 2, the parent adds 1,
// so a shared global would give 9 and 9 instead of 8 and 7.
if (parentExit !== 7 || childExit !== 8) {
  console.error("FAIL the global was not copied with the process image");
  process.exit(1);
}
if (privateRegions < 1 || privateSize !== 4) {
  console.error("FAIL the private region table does not describe one int");
  process.exit(1);
}
console.log("PASS a libc call and a suspend point share one function and the frames fork");
