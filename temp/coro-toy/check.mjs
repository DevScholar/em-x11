import { readFile } from "node:fs/promises";

const wasmPath = process.argv[2];
const bytes = await readFile(wasmPath);
const { instance } = await WebAssembly.instantiate(bytes, {});
const value = instance.exports.run_toy(20);

console.log(`run_toy(20) = ${value}`);

if (value !== 63) {
  console.error("FAIL expected 63");
  process.exit(1);
}
console.log("PASS the clang coroutine round trip works on wasm");
