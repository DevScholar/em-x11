// Drives the two instances for the polling demo.
//
// The second instance is linked with a JavaScript import the kernel calls at
// every turn. The host runs the new program with one plain resume, not a step
// loop. After the readiness byte is carried into the parent pipe, the host
// resumes the parent, takes the remote signal with status 5, queues it on the
// child module and resumes the child. The kernel polls the host between two of
// its own turns, so the handler runs while the suspend loop is still running.

import createParent from './parent.mjs';

function fail(message) {
  console.log(`FAIL ${message}`);
  process.exit(1);
}

const parent = await createParent();
parent._em_x11_poll_start();
if (parent._em_x11_poll_status() !== 2) {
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

const queued = [];
let polls = 0;
const releaseAt = 3;
child.forkablePollRemoteSignal = () => {
  polls++;
  // The signal waits until the new program has entered its loop, so the run
  // proves the poll reaches a process that is not parked on a host request.
  if (polls < releaseAt) {
    return 0n;
  }
  const next = queued.shift();
  return next === undefined ? 0n : BigInt((1 << 8) | next);
};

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

parent._em_x11_poll_resume();
if (parent._em_x11_poll_status() !== 5) {
  fail('the parent did not hand the remote signal to the host');
}
queued.push(parent._forkable_kernel_remote_signal_number());

childCode = child._forkable_kernel_resume();
if (child._em_x11_child_status() !== 3) {
  fail('the new program did not stop on its answer write');
}
forwardWrite();
childCode = child._forkable_kernel_resume();

const parentCode = parent._em_x11_poll_finish(childCode);
console.log(`signal poll parent ${parentCode} child ${childCode}`);
