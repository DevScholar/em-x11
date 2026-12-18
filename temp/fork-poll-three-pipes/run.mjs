// Drives the three pipes demo.
//
// Three pipes hold a parked writer and two parked readers, on three different
// tokens. One poll answer carries a writer field for the first pipe and reader
// fields for the other two, which is slot zero through slot two of the answer.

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
parent._em_x11_three_p_start();
if (parent._em_x11_three_p_status() !== 2) {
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

const reads = new Map();
const writes = new Map();
for (let index = 0; index < parent._forkable_kernel_exec_fd_count(); index++) {
  const fd = parent._forkable_kernel_exec_fd(index);
  const mode = parent._forkable_kernel_exec_fd_mode(index);
  const token = parent._forkable_kernel_exec_fd_token(index);
  if (mode === 1) {
    child._forkable_kernel_attach_relay_read(fd, token);
    reads.set(fd, token);
  }
  if (mode === 2) {
    child._forkable_kernel_attach_relay(fd, token);
    writes.set(fd, token);
  }
}
if (reads.size !== 2 || writes.size !== 1) {
  fail(`the new program holds ${reads.size} reads and ${writes.size} writes`);
}
const tokens = [...reads.values(), ...writes.values()];
if (new Set(tokens).size !== 3) {
  fail('the three descriptors do not use three different pipes');
}

const block = [path, ...argumentVector, '', ...environment, '', ''].join('\0');
const bytes = new TextEncoder().encode(block);
child.HEAPU8.set(bytes, child._forkable_kernel_argument_block());

let answer = 0n;
let polls = 0;
let answered = 0;
let parked = 0;
child.forkablePollRemoteSignal = () => {
  polls++;
  const value = answer;
  answer = 0n;
  if (value !== 0n) {
    answered++;
  }
  return value;
};

const readFds = [...reads.keys()];
const writeFds = [...writes.keys()];

// Every first request is refused, so the three processes park before the answer
// that names all three pipes arrives.
let parking = true;

let childCode = child._em_x11_child_main(bytes.length);
let status = child._em_x11_child_status();
let rounds = 0;

while (status !== 1) {
  if (++rounds > 48) {
    fail('the demo never finished');
  }
  if (status === 6/* the run stopped for the host */) {
    status = child._em_x11_child_status();
  }
  if (status === 7) {
    // Everything waits. One answer names the three pipes and the run continues
    // inside the same call.
    parked++;
    parking = false;
    const writerToken = writes.get(writeFds[0]);
    answer =
      field(writerToken, WAKE_WRITER) |
      field(reads.get(readFds[0]), WAKE_READER) |
      field(reads.get(readFds[1]), WAKE_READER);
    childCode = child._forkable_kernel_resume();
    status = child._em_x11_child_status();
    continue;
  }
  if (status === 3 && parking) {
    child._forkable_kernel_write_complete(0);
    childCode = child._forkable_kernel_resume();
    status = child._em_x11_child_status();
    continue;
  }
  if (status === 4 && parking) {
    child._forkable_kernel_read_complete(-1);
    childCode = child._forkable_kernel_resume();
    status = child._em_x11_child_status();
    continue;
  }
  if (status === 3) {
    const size = child._forkable_kernel_write_size();
    const address = child._forkable_kernel_write_address();
    const token = child._forkable_kernel_write_token();
    const payload = child.HEAPU8.slice(address, address + size);
    parent.HEAPU8.set(payload, parent._forkable_kernel_host_buffer());
    const accepted = parent._forkable_kernel_host_write(token, size);
    if (accepted !== size) {
      fail(`the first pipe took ${accepted} of ${size} bytes`);
    }
    child._forkable_kernel_write_complete(accepted);
    childCode = child._forkable_kernel_resume();
    status = child._em_x11_child_status();
    continue;
  }
  if (status === 4) {
    const wanted = child._forkable_kernel_read_size();
    const fd = child._forkable_kernel_read_fd();
    const token = reads.get(fd);
    parent.HEAPU8.set(new TextEncoder().encode('pp'), parent._forkable_kernel_host_buffer());
    parent._forkable_kernel_host_write(token, 2);
    const got = parent._forkable_kernel_host_read(token, wanted);
    if (got !== 2) {
      fail(`a read pipe gave ${got} bytes`);
    }
    const source = parent._forkable_kernel_host_buffer();
    child.HEAPU8.set(
      parent.HEAPU8.slice(source, source + got),
      child._forkable_kernel_read_address(),
    );
    child._forkable_kernel_read_complete(got);
    childCode = child._forkable_kernel_resume();
    status = child._em_x11_child_status();
    continue;
  }
  fail(`the new program stopped with status ${status}`);
}

if (parked !== 1 || answered !== 1) {
  fail(`the run parked ${parked} times and answered ${answered} times`);
}
const parentCode = parent._em_x11_three_p_finish(childCode);
console.log(`three pipes parent ${parentCode} child ${childCode} polls ${polls}`);
