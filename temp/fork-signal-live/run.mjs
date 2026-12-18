// Drives the two instances for the live signal demo.
//
// The parent stops at the exec. The host starts the new program and steps it one
// turn at a time. After the readiness write is carried into the parent pipe and
// one more step, the host resumes the parent, which sends SIGUSR1 to the exec'd
// pid. The parent kernel reports the target and the number with status 5. The
// host delivers the signal into the second instance and keeps stepping it, so
// the handler runs while the suspend loop is still in progress.

import createParent from './parent.mjs';

function fail(message) {
  console.log(`FAIL ${message}`);
  process.exit(1);
}

const parent = await createParent();
parent._em_x11_live_start();
if (parent._em_x11_live_status() !== 2) {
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
childCode = child._forkable_kernel_step();
if (child._em_x11_child_status() !== 6) {
  fail('the new program did not stay in its suspend loop');
}

parent._em_x11_live_resume();
if (parent._em_x11_live_status() !== 5) {
  fail('the parent did not hand the remote signal to the host');
}
const number = parent._forkable_kernel_remote_signal_number();
if (number !== 10) {
  fail(`the parent reported signal ${number}`);
}
child._forkable_kernel_deliver_signal(1, number);

let steps = 1;
for (let guard = 0; guard < 64; guard++) {
  const status = child._em_x11_child_status();
  if (status === 3) {
    forwardWrite();
  } else if (status !== 6) {
    break;
  }
  childCode = child._forkable_kernel_step();
  steps++;
}

const parentCode = parent._em_x11_live_finish(childCode);
console.log(
  `signal live parent ${parentCode} child ${childCode} steps ${steps}`,
);
