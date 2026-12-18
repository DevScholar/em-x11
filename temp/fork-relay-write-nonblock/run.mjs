// Drives the nonblocking relay write demo.
//
// The reader in the first instance never runs until the end, so the parent pipe
// fills on the first write and the following two find no room. Each answer goes
// straight back to the program, because a nonblocking write reports what landed
// and never keeps the request open.

import createParent from './parent.mjs';

function fail(message) {
  console.log(`FAIL ${message}`);
  process.exit(1);
}

const parent = await createParent();
parent._em_x11_nbw_start();
if (parent._em_x11_nbw_status() !== 2) {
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

const { default: createChild } = await import('./child.mjs');
const child = await createChild();

let writeToken = -1;
for (let index = 0; index < parent._forkable_kernel_exec_fd_count(); index++) {
  const fd = parent._forkable_kernel_exec_fd(index);
  const mode = parent._forkable_kernel_exec_fd_mode(index);
  const token = parent._forkable_kernel_exec_fd_token(index);
  if (mode === 1) {
    child._forkable_kernel_attach_relay_read(fd, token);
  }
  if (mode === 2) {
    child._forkable_kernel_attach_relay(fd, token);
    writeToken = token;
  }
}

const block = [path, ...argumentVector, '', ...environment, '', ''].join('\0');
const bytes = new TextEncoder().encode(block);
child.HEAPU8.set(bytes, child._forkable_kernel_argument_block());

const accepted_counts = [];
let childCode = child._em_x11_child_main(bytes.length);
let status = child._em_x11_child_status();

while (status === 3) {
  const size = child._forkable_kernel_write_size();
  const address = child._forkable_kernel_write_address();
  const payload = child.HEAPU8.slice(address, address + size);
  parent.HEAPU8.set(payload, parent._forkable_kernel_host_buffer());
  const accepted = parent._forkable_kernel_host_write(writeToken, size);
  accepted_counts.push(accepted);
  child._forkable_kernel_write_complete(accepted);
  childCode = child._forkable_kernel_resume();
  status = child._em_x11_child_status();
  if (status === 7) {
    fail('a nonblocking write parked the process');
  }
}

if (accepted_counts.join(',') !== '128,0,0') {
  fail(`the host answered ${accepted_counts.join(',')}, expected 128,0,0`);
}
const parentCode = parent._em_x11_nbw_finish(childCode);
console.log(`relay nbwrite parent ${parentCode} child ${childCode}`);
console.log(`relay nbwrite answers ${accepted_counts.join(',')}`);
