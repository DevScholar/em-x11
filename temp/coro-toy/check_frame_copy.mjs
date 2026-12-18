import { readFile } from "node:fs/promises";

const wasmPath = process.argv[2];
const bytes = await readFile(wasmPath);
const { instance } = await WebAssembly.instantiate(bytes, {});
const value = instance.exports.run_frame_copy(20);
const spillOffset = instance.exports.read_frame_copy_spill_offset();

// Parent resumes with first = 21, so 42 + 21 = 63.
// Clone resumes with the overwritten spilled value 100, so 200 + 100 = 300.
console.log(`run_frame_copy(20) = ${value} spill offset ${spillOffset}`);

if (value !== 63300) {
  console.error("FAIL expected 63300");
  process.exit(1);
}
console.log("PASS a byte copy of the frame resumes as an independent continuation");
