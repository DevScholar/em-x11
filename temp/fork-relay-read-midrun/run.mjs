// Drives the relay read mid run wake demo.
//
// The reader in the second instance asks for five bytes and parks, because the
// parent pipe is empty. The host then resumes the instance once and does nothing
// else. The parent process in that instance keeps looping, and the host poll
// hook fires at every turn. On its third turn the hook puts the word into the
// pipe and wakes the parked reader, which asks again in the middle of the same
// run. The wake therefore lands while the instance is running, not between two
// host calls.

import createParent from './parent.mjs';

function fail(message) {
  console.log(`FAIL ${message}`);
  process.exit(1);
}

const parent = await createParent();
parent._em_x11_mid_start();
if (parent._em_x11_mid_status() !== 2) {
  fail('parent did not stop at an exec');
}

const path = parent.UTF8ToString(parent._microkernel_exec_path());
const argumentVector = [];
for (let index = 0; index < parent._microkernel_exec_argc(); index++) {
  argumentVector.push(
    parent.UTF8ToString(parent._microkernel_exec_argv(index)),
  );
}
const environment = [];
for (let index = 0; index < parent._microkernel_exec_envc(); index++) {
  environment.push(parent.UTF8ToString(parent._microkernel_exec_env(index)));
}

const { default: createChild } = await import('./child.mjs');
const child = await createChild();

let readFd = -1;
let readToken = -1;
for (let index = 0; index < parent._microkernel_exec_fd_count(); index++) {
  const fd = parent._microkernel_exec_fd(index);
  const mode = parent._microkernel_exec_fd_mode(index);
  const token = parent._microkernel_exec_fd_token(index);
  if (mode === 1) {
    child._microkernel_attach_relay_read(fd, token);
    readFd = fd;
    readToken = token;
  }
}

const block = [path, ...argumentVector, '', ...environment, '', ''].join('\0');
const bytes = new TextEncoder().encode(block);
child.HEAPU8.set(bytes, child._microkernel_argument_block());

let childCode = child._em_x11_child_main(bytes.length);
let status = child._em_x11_child_status();
if (status !== 4) {
  fail(`the reader did not ask first, status ${status}`);
}
const wanted = child._microkernel_read_size();
const empty = parent._microkernel_host_read(readToken, wanted);
if (empty !== -1) {
  fail(`the parent pipe reported ${empty} bytes instead of an empty pipe`);
}
child._microkernel_read_complete(-1);

const word = new TextEncoder().encode('hello');
let polls = 0;
let wakes = 0;
child.forkablePollRemoteSignal = () => {
  polls++;
  if (polls === 3 && wakes === 0) {
    parent.HEAPU8.set(word, parent._microkernel_host_buffer());
    const written = parent._microkernel_host_write(readToken, word.length);
    if (written !== word.length) {
      fail(`the parent pipe took ${written} bytes of the word`);
    }
    wakes = child._microkernel_wake_reader(readToken);
  }
  return 0n;
};

// One resume carries the loop and the wake. Nothing else runs on the host
// between the park and the second request.
childCode = child._microkernel_resume();
status = child._em_x11_child_status();
if (wakes !== 1) {
  fail(`the poll woke ${wakes} readers`);
}
if (status !== 4) {
  fail(`the woken reader did not ask inside the run, status ${status}`);
}
console.log(`relay midrun polls ${polls}`);

const got = parent._microkernel_host_read(readToken, wanted);
if (got !== word.length) {
  fail(`the parent pipe gave ${got} bytes`);
}
const source = parent._microkernel_host_buffer();
const target = child._microkernel_read_address();
child.HEAPU8.set(parent.HEAPU8.slice(source, source + got), target);
child._microkernel_read_complete(got);
childCode = child._microkernel_resume();

const parentCode = parent._em_x11_mid_finish(childCode);
console.log(`relay midrun parent ${parentCode} child ${childCode}`);
