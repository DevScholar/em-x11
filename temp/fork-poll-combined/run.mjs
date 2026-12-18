// Drives the combined poll demo.
//
// The reader in the second instance parks on an empty relayed descriptor. The
// host runs the instance once and only the poll hook speaks during that run. On
// its second turn the hook answers with one number that carries a wake for the
// parked reader and a signal for the looping parent, and the kernel applies both
// in the same turn.

import createParent from './parent.mjs';

const SIGNAL_NUMBER = 10;
const WAKE_READER = 1;

function fail(message) {
  console.log(`FAIL ${message}`);
  process.exit(1);
}

const parent = await createParent();
parent._em_x11_comb_start();
if (parent._em_x11_comb_status() !== 2) {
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

let readToken = -1;
for (let index = 0; index < parent._forkable_kernel_exec_fd_count(); index++) {
  const fd = parent._forkable_kernel_exec_fd(index);
  const mode = parent._forkable_kernel_exec_fd_mode(index);
  const token = parent._forkable_kernel_exec_fd_token(index);
  if (mode === 1) {
    child._forkable_kernel_attach_relay_read(fd, token);
    readToken = token;
  }
}

const block = [path, ...argumentVector, '', ...environment, '', ''].join('\0');
const bytes = new TextEncoder().encode(block);
child.HEAPU8.set(bytes, child._forkable_kernel_argument_block());

let childCode = child._em_x11_child_main(bytes.length);
let status = child._em_x11_child_status();
if (status !== 4) {
  fail(`the reader did not ask first, status ${status}`);
}
const wanted = child._forkable_kernel_read_size();
const empty = parent._forkable_kernel_host_read(readToken, wanted);
if (empty !== -1) {
  fail(`the parent pipe reported ${empty} bytes instead of an empty pipe`);
}
child._forkable_kernel_read_complete(-1);

let polls = 0;
let answered = 0;
child.forkablePollRemoteSignal = () => {
  polls++;
  if (polls !== 2 || answered !== 0) {
    return 0n;
  }
  answered = 1;
  const word = new TextEncoder().encode('abc');
  parent.HEAPU8.set(word, parent._forkable_kernel_host_buffer());
  const written = parent._forkable_kernel_host_write(readToken, word.length);
  if (written !== word.length) {
    fail(`the parent pipe took ${written} bytes`);
  }
  // One answer, two effects. The first sixteen bits are a signal number and its
  // target, and a bit in the reader mask names the pipe.
  return (
    BigInt(((1 & 0xff) << 8) | (SIGNAL_NUMBER & 0xff)) |
    (1n << BigInt(32 + (readToken & 0x7)))
  );
};

// Nothing runs on the host between the park and this resume, so both effects of
// the poll answer land inside the run.
childCode = child._forkable_kernel_resume();
status = child._em_x11_child_status();
if (answered !== 1) {
  fail('the poll hook never answered');
}
if (status !== 4) {
  fail(`the woken reader did not ask inside the run, status ${status}`);
}
console.log(`poll combined polls ${polls}`);

const got = parent._forkable_kernel_host_read(readToken, wanted);
if (got !== 3) {
  fail(`the parent pipe gave ${got} bytes`);
}
const source = parent._forkable_kernel_host_buffer();
const target = child._forkable_kernel_read_address();
child.HEAPU8.set(parent.HEAPU8.slice(source, source + got), target);
child._forkable_kernel_read_complete(got);
childCode = child._forkable_kernel_resume();

const parentCode = parent._em_x11_comb_finish(childCode);
console.log(`poll combined parent ${parentCode} child ${childCode}`);
