// Drives the two pipes demo.
//
// Two readers park on two different relayed descriptors, so two different pipe
// tokens wait. The host resumes the instance once, and the poll hook answers that
// run with one number that names both tokens. Each field is a two bit token and
// two wake bits.

import createParent from './parent.mjs';

const WAKE_READER = 1;
const WAKE_WRITER = 2;

function field(token, kind) {
  return (
    (kind & WAKE_READER ? 1n << BigInt(32 + (token & 0x7)) : 0n) |
    (kind & WAKE_WRITER ? 1n << BigInt(40 + (token & 0x7)) : 0n)
  );
}

function fail(message) {
  console.log(`FAIL ${message}`);
  process.exit(1);
}

const parent = await createParent();
parent._em_x11_two_p_start();
if (parent._em_x11_two_p_status() !== 2) {
  fail('parent did not stop at an exec');
}

const path = parent.UTF8ToString(parent._forkable_kernel_exec_path());
const argumentVector = [];
const environment = [];
for (let index = 0; index < parent._forkable_kernel_exec_argc(); index++) {
  argumentVector.push(
    parent.UTF8ToString(parent._forkable_kernel_exec_argv(index)),
  );
}
for (let index = 0; index < parent._forkable_kernel_exec_envc(); index++) {
  environment.push(parent.UTF8ToString(parent._forkable_kernel_exec_env(index)));
}

const { default: createChild } = await import('./child.mjs');
const child = await createChild();

const tokens = [];
for (let index = 0; index < parent._forkable_kernel_exec_fd_count(); index++) {
  const fd = parent._forkable_kernel_exec_fd(index);
  const mode = parent._forkable_kernel_exec_fd_mode(index);
  const token = parent._forkable_kernel_exec_fd_token(index);
  if (mode === 1) {
    child._forkable_kernel_attach_relay_read(fd, token);
    tokens.push({ fd, token });
  }
}
if (tokens.length !== 2 || tokens[0].token === tokens[1].token) {
  fail('the new program does not hold two different relayed pipes');
}

const block = [path, ...argumentVector, '', ...environment, '', ''].join('\0');
const bytes = new TextEncoder().encode(block);
child.HEAPU8.set(bytes, child._forkable_kernel_argument_block());

let answered = 0;
let polls = 0;
child.forkablePollRemoteSignal = () => {
  polls++;
  if (answered !== 0) {
    return 0n;
  }
  answered = 1;
  // One answer, both tokens.
  return (
    field(tokens[0].token, WAKE_READER) | field(tokens[1].token, WAKE_READER)
  );
};

let childCode = child._em_x11_child_main(bytes.length);
let status = child._em_x11_child_status();
let rounds = 0;
let served = 0;

while (status !== 1) {
  if (++rounds > 32) {
    fail('the demo never finished');
  }
  if (status !== 4) {
    fail(`the new program stopped with status ${status}`);
  }
  // The host hands the byte over before it answers, because the wake only makes
  // the request appear again.
  const wanted = child._forkable_kernel_read_size();
  const fd = child._forkable_kernel_read_fd();
  const entry = tokens.find((item) => item.fd === fd);
  if (!entry) {
    fail(`the request came from fd ${fd}, which is not a relayed read`);
  }
  const word = new TextEncoder().encode('p');
  parent.HEAPU8.set(word, parent._forkable_kernel_host_buffer());
  const accepted = parent._forkable_kernel_host_write(entry.token, word.length);
  if (accepted !== word.length) {
    fail(`the parent pipe took ${accepted} bytes`);
  }
  const got = parent._forkable_kernel_host_read(entry.token, wanted);
  if (got !== 1) {
    fail(`the parent pipe gave ${got} bytes`);
  }
  const source = parent._forkable_kernel_host_buffer();
  const target = child._forkable_kernel_read_address();
  child.HEAPU8.set(parent.HEAPU8.slice(source, source + got), target);
  child._forkable_kernel_read_complete(got);
  served++;
  childCode = child._forkable_kernel_resume();
  status = child._em_x11_child_status();
}

if (served !== 2) {
  fail(`the run served ${served} reads`);
}
if (answered !== 1) {
  fail('the hook never answered once for both tokens');
}
const parentCode = parent._em_x11_two_p_finish(childCode);
console.log(`two pipes parent ${parentCode} child ${childCode} polls ${polls}`);
