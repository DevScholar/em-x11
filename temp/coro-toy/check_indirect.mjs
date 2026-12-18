import { readFile } from "node:fs/promises";

const wasmPath = process.argv[2];
const bytes = await readFile(wasmPath);
const { instance } = await WebAssembly.instantiate(bytes, {});
const { indirect_entry: indirectEntry, indirect_direct: indirectDirect } =
  instance.exports;

const viaTable = indirectEntry(10, 0);
const viaPlain = indirectEntry(10, 1);
const viaDirect = indirectDirect(10);
console.log(`indirect_entry(10, 0) = ${viaTable}`);
console.log(`indirect_entry(10, 1) = ${viaPlain}`);
console.log(`indirect_direct(10) = ${viaDirect}`);

if (viaTable !== 21 || viaPlain !== 15 || viaDirect !== 21) {
  console.error("FAIL unexpected values");
  process.exit(1);
}
console.log("PASS bounded indirect calls and direct trampolines agree");
