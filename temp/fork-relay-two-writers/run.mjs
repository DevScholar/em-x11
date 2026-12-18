// Drives the relay two writer demo.
//
// Both writers in the second instance write 200 bytes into the same relayed
// descriptor. The parent pipe holds 128, so the first writer fills it and parks,
// and the second writer parks on its first request. The host drains the pipe and
// wakes the waiters, and the queue hands the room to the oldest one first, so
// each wake moves a single writer. The reader child in the first instance then
// sees 400 bytes, each byte once.

import createParent from './parent.mjs';

function fail(message) {
  console.log(`FAIL ${message}`);
  process.exit(1);
}

const parent = await createParent();
parent._em_x11_two_start();
if (parent._em_x11_two_status() !== 2) {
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

for (let index = 0; index < parent._forkable_kernel_exec_fd_count(); index++) {
  const fd = parent._forkable_kernel_exec_fd(index);
  const mode = parent._forkable_kernel_exec_fd_mode(index);
  const token = parent._forkable_kernel_exec_fd_token(index);
  if (mode === 1) {
    child._forkable_kernel_attach_relay_read(fd, token);
  }
  if (mode === 2) {
    child._forkable_kernel_attach_relay(fd, token);
  }
}

const block = [path, ...argumentVector, '', ...environment, '', ''].join('\0');
const bytes = new TextEncoder().encode(block);
child.HEAPU8.set(bytes, child._forkable_kernel_argument_block());

let childCode = child._em_x11_child_main(bytes.length);
let status = child._em_x11_child_status();
let totalWake = 0;
let rounds = 0;

while (status !== 1) {
  if (++rounds > 64) {
    fail('the relay writes never finished');
  }
  if (status === 3) {
    const size = child._forkable_kernel_write_size();
    const address = child._forkable_kernel_write_address();
    const token = child._forkable_kernel_write_token();
    const payload = child.HEAPU8.slice(address, address + size);
    parent.HEAPU8.set(payload, parent._forkable_kernel_host_buffer());
    const accepted = parent._forkable_kernel_host_write(token, size);
    child._forkable_kernel_write_complete(accepted);
    // The reader stays idle until both writers are parked, which is what lets
    // the second request of each writer meet a full pipe.
    childCode = child._forkable_kernel_resume();
    status = child._em_x11_child_status();
    continue;
  }
  if (status !== 7) {
    fail(`the new program stopped with status ${status}`);
  }
  const token = child._forkable_kernel_write_token();
  parent._em_x11_two_resume();
  const woken = child._forkable_kernel_wake_writer(token);
  if (woken > 1) {
    fail(`one wake moved ${woken} writers, the queue hands one at a time`);
  }
  totalWake += woken;
  if (woken > 0) {
    childCode = child._forkable_kernel_resume();
  }
  status = child._em_x11_child_status();
}

if (totalWake < 2) {
  fail(`the wakes moved ${totalWake} writers, both waiters have to be served`);
}
const parentCode = parent._em_x11_two_finish(childCode);
console.log(`relay two parent ${parentCode} child ${childCode} wake ${totalWake}`);
