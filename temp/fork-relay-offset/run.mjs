// Drives the relay write offset demo.
//
// The reader child drains 64 bytes per turn in the first instance. The new
// program writes 200 bytes through a relayed descriptor, so every write request
// crosses the host. The host forwards each request into the parent pipe, tells
// the second instance how many bytes were taken, and gives the reader turns in
// between. The kernel keeps the offset, so the second request carries only the
// bytes the pipe did not take.

import createParent from './parent.mjs';

function fail(message) {
  console.log(`FAIL ${message}`);
  process.exit(1);
}

const parent = await createParent();
parent._em_x11_relay_start();
if (parent._em_x11_relay_status() !== 2) {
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
const requests = [];
let refused = 0;

while (status !== 1) {
  if (status === 3) {
    const size = child._forkable_kernel_write_size();
    const address = child._forkable_kernel_write_address();
    const token = child._forkable_kernel_write_token();
    requests.push(size);
    if (requests.length > 32) {
      fail('the relay write never finished');
    }
    // The first request is refused once, which the host reports as zero bytes
    // taken. A blocking relay write parks on that answer, the run reports that
    // every process is waiting, and only the wake call below moves it again.
    if (refused === 0) {
      refused = 1;
      child._forkable_kernel_write_complete(0);
      // The next run has nothing to do, so it reports that every process is
      // waiting on the host rather than a finished program.
      childCode = child._forkable_kernel_resume();
      status = child._em_x11_child_status();
      continue;
    }
    const payload = child.HEAPU8.slice(address, address + size);
    parent.HEAPU8.set(payload, parent._forkable_kernel_host_buffer());
    const accepted = parent._forkable_kernel_host_write(token, size);
    child._forkable_kernel_write_complete(accepted);
    // The reader needs turns of its own before the pipe has room again.
    parent._em_x11_relay_resume();
    childCode = child._forkable_kernel_resume();
    status = child._em_x11_child_status();
    continue;
  }
  if (status !== 7) {
    fail(`the new program stopped with status ${status}`);
  }
  const token = child._forkable_kernel_write_token();
  parent._em_x11_relay_resume();
  const woken = child._forkable_kernel_wake_writer(token);
  if (woken !== 1) {
    fail(`the parked writer woke ${woken} processes`);
  }
  childCode = child._forkable_kernel_resume();
  status = child._em_x11_child_status();
}

const parentCode = parent._em_x11_relay_finish(childCode);
console.log(`relay offset parent ${parentCode} child ${childCode}`);
console.log(`relay offset requests ${requests.join(',')}`);
