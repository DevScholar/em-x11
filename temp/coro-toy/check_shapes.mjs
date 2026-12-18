import { readFile } from "node:fs/promises";

const wasmPath = process.argv[2];
const bytes = await readFile(wasmPath);
const { instance } = await WebAssembly.instantiate(bytes, {});
const { run_shapes: runShapes } = instance.exports;

// two_points(3) = (4 * 2) + 4 = 12
// in_loop(5) = 0 + 1 + 2 + 3 + 4 = 10
// branchy(12) = 13, branchy(7) = 9, branchy(1) = 4
// chain(20) = toy_leaf(20) + 1 = 64
const expected = 12 + 10 + 13 + 9 + 4 + 64;
const value = runShapes(5);
console.log(`run_shapes(5) = ${value}`);

if (value !== expected) {
  console.error(`FAIL expected ${expected}`);
  process.exit(1);
}
console.log("PASS multi suspend, loops, branches and propagation all agree");
