import { readFile } from "node:fs/promises";

const wasmPath = process.argv[2];
const bytes = await readFile(wasmPath);
const { instance } = await WebAssembly.instantiate(bytes, {});
const { toy_entry: toyEntry } = instance.exports;

const first = toyEntry(20);
const second = toyEntry(1);
console.log(`toy_entry(20) = ${first}`);
console.log(`toy_entry(1) = ${second}`);

if (first !== 63) {
  console.error("FAIL expected 63");
  process.exit(1);
}
if (second !== 6) {
  console.error("FAIL expected 6 on the second call");
  process.exit(1);
}
console.log("PASS the annotated function runs as a coroutine through the driver");
