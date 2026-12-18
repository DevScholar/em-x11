// Drives the parent instance and the instance that runs the new program.
//
// The parent stops when the child asks for another instance. The host reads the
// path, starts the second instance, marks the inherited read end as a read
// relay, and runs the new program. A read on a relayed descriptor stops the
// second instance with status 4, so the host moves the bytes out of the pipe in
// the first instance, writes them into the second image, and resumes.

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

const modules = new Map([['/bin/reader', () => import('./child.mjs')]]);
const loadModule = modules.get(path);
if (!loadModule) {
  fail(`no module is mapped to ${path}`);
}
const { default: createChild } = await loadModule();
const child = await createChild();

let readRelays = 0;
for (let index = 0; index < parent._forkable_kernel_exec_fd_count(); index++) {
  const fd = parent._forkable_kernel_exec_fd(index);
  const mode = parent._forkable_kernel_exec_fd_mode(index);
  const token = parent._forkable_kernel_exec_fd_token(index);
  if (mode === 1) {
    child._forkable_kernel_attach_relay_read(fd, token);
    readRelays++;
  }
  if (mode === 2) {
    child._forkable_kernel_attach_relay(fd, token);
  }
}
if (readRelays === 0) {
  fail('the inherited read end was not exported');
}

const block = [path, ...argumentVector, '', ...environment, '', ''].join('\0');
const bytes = new TextEncoder().encode(block);
child.HEAPU8.set(bytes, child._forkable_kernel_argument_block());
let childCode = child._em_x11_child_main(bytes.length);

for (let guard = 0; guard < 8; guard++) {
  const status = child._em_x11_child_status();
  if (status === 4) {
    const size = child._forkable_kernel_read_size();
    const address = child._forkable_kernel_read_address();
    const token = child._forkable_kernel_read_token();
    const accepted = parent._forkable_kernel_host_read(token, size);
    if (accepted > 0) {
      const staging = parent._forkable_kernel_host_buffer();
      const payload = parent.HEAPU8.slice(staging, staging + accepted);
      child.HEAPU8.set(payload, address);
    }
    child._forkable_kernel_read_complete(accepted);
    childCode = child._forkable_kernel_resume();
    continue;
  }
  if (status === 3) {
    const size = child._forkable_kernel_write_size();
    const address = child._forkable_kernel_write_address();
    const token = child._forkable_kernel_write_token();
    const payload = child.HEAPU8.slice(address, address + size);
    parent.HEAPU8.set(payload, parent._forkable_kernel_host_buffer());
    const accepted = parent._forkable_kernel_host_write(token, size);
    child._forkable_kernel_write_complete(accepted);
    childCode = child._forkable_kernel_resume();
    continue;
  }
  break;
}

const parentCode = parent._em_x11_relay_finish(childCode);
console.log(`relay parent ${parentCode} child ${childCode}`);
