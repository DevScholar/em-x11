// Drives the two instances for the cross instance signal demo.
//
// The parent stops at the exec and hands the path and descriptor table to the
// host. The new program writes a readiness byte, which the host copies into the
// parent pipe, and then parks on a relayed read. The host resumes the parent,
// which sends SIGUSR1 to the exec'd pid. That process lives in the second
// instance, so the parent kernel stops with status 5 and leaves the target and
// the number for the host. The host delivers the signal into the new instance,
// which interrupts the parked read, and the answer byte travels back the same
// way as the readiness byte.

import createParent from './parent.mjs';

function fail(message) {
  console.log(`FAIL ${message}`);
  process.exit(1);
}

const parent = await createParent();
parent._em_x11_signal_start();
if (parent._em_x11_signal_status() !== 2) {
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

function forwardWrite() {
  const size = child._forkable_kernel_write_size();
  const address = child._forkable_kernel_write_address();
  const token = child._forkable_kernel_write_token();
  const payload = child.HEAPU8.slice(address, address + size);
  parent.HEAPU8.set(payload, parent._forkable_kernel_host_buffer());
  const accepted = parent._forkable_kernel_host_write(token, size);
  child._forkable_kernel_write_complete(accepted);
  if (accepted !== size) {
    fail('the parent pipe took fewer bytes than the write');
  }
}

if (child._em_x11_child_status() !== 3) {
  fail('the new program did not stop on its readiness write');
}
forwardWrite();
childCode = child._forkable_kernel_resume();
if (child._em_x11_child_status() !== 4) {
  fail('the new program did not park on the relayed read');
}

parent._em_x11_signal_resume();
if (parent._em_x11_signal_status() !== 5) {
  fail('the parent did not hand the remote signal to the host');
}
const target = parent._forkable_kernel_remote_signal_pid();
const number = parent._forkable_kernel_remote_signal_number();
if (target <= 1 || number !== 10) {
  fail(`the parent reported target ${target} and signal ${number}`);
}

child._forkable_kernel_deliver_signal(1, number);
childCode = child._forkable_kernel_resume();
if (child._em_x11_child_status() !== 3) {
  fail('the new program did not stop on its answer write');
}
forwardWrite();
childCode = child._forkable_kernel_resume();

const parentCode = parent._em_x11_signal_finish(childCode);
console.log(`signal instance parent ${parentCode} child ${childCode}`);
