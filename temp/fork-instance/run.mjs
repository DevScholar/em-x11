// Drives the two instances.
//
// The parent instance runs until the child asks for another instance. The host
// reads the path, the arguments and the environment out of the parent kernel,
// looks the path up in its module table, starts the second instance, writes the
// same strings into that instance's start block, and hands the exit code back.
// The parent then finishes its waitpid and both exit codes are printed.

import createParent from './parent.mjs';

function fail(message) {
  console.log(`FAIL ${message}`);
  process.exit(1);
}

const parent = await createParent();
parent._em_x11_exec_start();

const status = parent._em_x11_exec_status();
if (status !== 2) {
  fail(`parent run status ${status} instead of 2`);
}

const path = parent.UTF8ToString(parent._forkable_kernel_exec_path());
const argumentVector = [];
for (let index = 0; index < parent._forkable_kernel_exec_argc(); index++) {
  argumentVector.push(
    parent.UTF8ToString(parent._forkable_kernel_exec_argv(index)),
  );
}
const environment = [];
for (let index = 0; index < parent._forkable_kernel_exec_envc(); index++) {
  environment.push(parent.UTF8ToString(parent._forkable_kernel_exec_env(index)));
}

const modules = new Map([['/bin/prog_b', () => import('./child.mjs')]]);
const loadModule = modules.get(path);
if (!loadModule) {
  fail(`no module is mapped to ${path}`);
}
const { default: createChild } = await loadModule();
const child = await createChild();

if (!parent.HEAPU8 || !child.HEAPU8) {
  fail('HEAPU8 is not exposed, cannot compare the two memories');
}
if (parent.HEAPU8.buffer === child.HEAPU8.buffer) {
  fail('the two instances share one memory');
}

const block = [path, ...argumentVector, '', ...environment, '', ''].join('\0');
const bytes = new TextEncoder().encode(block);
const capacity = child._forkable_kernel_argument_capacity();
if (bytes.length > capacity) {
  fail(`the start block needs ${bytes.length} bytes, capacity is ${capacity}`);
}
child.HEAPU8.set(bytes, child._forkable_kernel_argument_block());

const childCode = child._em_x11_child_main(bytes.length);
const parentCode = parent._em_x11_exec_finish(childCode);
console.log(
  `exec path parent ${parentCode} child ${childCode} program ${path} ` +
    `args ${argumentVector.join(',')} env ${environment.join(',')}`,
);
