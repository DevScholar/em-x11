import { readFile } from "node:fs/promises";

const wasmPath = process.argv[2];
const bytes = await readFile(wasmPath);
const { instance } = await WebAssembly.instantiate(bytes, {});
const { entry, child_value: childValue } = instance.exports;

console.log(`exported child_value() = ${childValue()}`);
console.log(`exported entry() = ${entry()}`);

if (childValue() !== 42) {
  console.error("FAIL child_value was not rewritten to 42");
  process.exit(1);
}
if (entry() !== 43) {
  console.error("FAIL entry did not observe the rewritten value");
  process.exit(1);
}
console.log("PASS the linked pass rewrote the merged module");
