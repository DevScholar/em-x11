// Drives the parent and child instances for the close on exec demo.
//
// The parent stops when the child asks for another instance. The host reads the
// path, the arguments, the environment and the descriptor list, starts the
// second instance, marks the inherited write end as a relay, and runs the new
// program. Only descriptor 1 should be in that list, because the other ends
// carry O_CLOEXEC or FD_CLOEXEC. The host prints the exported count so the
// script can assert it.

import createParent from './parent.mjs';

function fail(message) {
  console.log(`FAIL ${message}`);
  process.exit(1);
}

const parent = await createParent();
parent._em_x11_cloexec_start();
if (parent._em_x11_cloexec_status() !== 2) {
  fail('parent did not stop at an exec');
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

const exportedCount = parent._forkable_kernel_exec_fd_count();
for (let index = 0; index < exportedCount; index++) {
  const fd = parent._forkable_kernel_exec_fd(index);
  const mode = parent._forkable_kernel_exec_fd_mode(index);
  const token = parent._forkable_kernel_exec_fd_token(index);
  if (mode === 2) {
    child._forkable_kernel_attach_relay(fd, token);
  }
}

const block = [path, ...argumentVector, '', ...environment, '', ''].join('\0');
const bytes = new TextEncoder().encode(block);
child.HEAPU8.set(bytes, child._forkable_kernel_argument_block());
let childCode = child._em_x11_child_main(bytes.length);

if (child._em_x11_child_status() === 3) {
  const size = child._forkable_kernel_write_size();
  const address = child._forkable_kernel_write_address();
  const token = child._forkable_kernel_write_token();
  const payload = child.HEAPU8.slice(address, address + size);
  parent.HEAPU8.set(payload, parent._forkable_kernel_host_buffer());
  const accepted = parent._forkable_kernel_host_write(token, size);
  child._forkable_kernel_write_complete(accepted);
  childCode = child._forkable_kernel_resume();
}

const parentCode = parent._em_x11_cloexec_finish(childCode);
console.log(
  `cloexec parent ${parentCode} execfds ${exportedCount} child ${childCode}`,
);
