// Drives the both wakes demo.
//
// The reader parks on the empty pipe and the writer fills it and parks on its
// next request, so one process waits to read and one waits to write on the same
// pipe. The host resumes the instance once and the poll hook answers with both
// wake bits set for that token. One answer moves both processes, the reader takes
// its three bytes and the writer continues when the host makes room.

import createParent from './parent.mjs';

const WAKE_BOTH = 3;

function fail(message) {
  console.log(`FAIL ${message}`);
  process.exit(1);
}

const parent = await createParent();
parent._em_x11_both_start();
if (parent._em_x11_both_status() !== 2) {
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
let writeToken = -1;
for (let index = 0; index < parent._forkable_kernel_exec_fd_count(); index++) {
  const fd = parent._forkable_kernel_exec_fd(index);
  const mode = parent._forkable_kernel_exec_fd_mode(index);
  const token = parent._forkable_kernel_exec_fd_token(index);
  if (mode === 1) {
    child._forkable_kernel_attach_relay_read(fd, token);
    readToken = token;
  }
  if (mode === 2) {
    child._forkable_kernel_attach_relay(fd, token);
    writeToken = token;
  }
}
if (readToken !== writeToken) {
  fail('the two descriptors do not share one pipe');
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
  // One bit in each mask, so the reader and the writer of that pipe move.
  return (
    (1n << BigInt(32 + (readToken & 0x7))) | (1n << BigInt(40 + (readToken & 0x7)))
  );
};

let childCode = child._em_x11_child_main(bytes.length);
let status = child._em_x11_child_status();
let rounds = 0;
let wakeCalls = 0;
let readerServedByHook = false;

while (status !== 1) {
  if (++rounds > 64) {
    fail('the demo never finished');
  }
  if (status === 3) {
    const size = child._forkable_kernel_write_size();
    const address = child._forkable_kernel_write_address();
    const payload = child.HEAPU8.slice(address, address + size);
    parent.HEAPU8.set(payload, parent._forkable_kernel_host_buffer());
    const accepted = parent._forkable_kernel_host_write(writeToken, size);
    child._forkable_kernel_write_complete(accepted);
    childCode = child._forkable_kernel_resume();
    status = child._em_x11_child_status();
    continue;
  }
  if (status === 4) {
    // A read request that arrives after the hook answered, and before any
    // explicit wake call, is the reader moving inside that run.
    if (answered === 1 && wakeCalls === 0) {
      readerServedByHook = true;
    }
    const wanted = child._forkable_kernel_read_size();
    const got = parent._forkable_kernel_host_read(readToken, wanted);
    if (got > 0) {
      const source = parent._forkable_kernel_host_buffer();
      const target = child._forkable_kernel_read_address();
      child.HEAPU8.set(parent.HEAPU8.slice(source, source + got), target);
    }
    child._forkable_kernel_read_complete(got);
    childCode = child._forkable_kernel_resume();
    status = child._em_x11_child_status();
    continue;
  }
  if (status !== 7) {
    fail(`the new program stopped with status ${status}`);
  }
  // Later blocks only need room in the pipe, so the host drains it and wakes the
  // writer on its own.
  // Before the reader has its bytes the host must not drain, or the head of the
  // pipe would be gone when the read request arrives.
  if (!readerServedByHook) {
    if (child._forkable_kernel_wake_reader(readToken) === 0) {
      fail('the parked reader did not wake');
    }
    wakeCalls++;
    childCode = child._forkable_kernel_resume();
    status = child._em_x11_child_status();
    continue;
  }
  const drained = parent._forkable_kernel_host_read(readToken, 64);
  const wokeWriter = child._forkable_kernel_wake_writer(writeToken);
  const wokeReaderLate = child._forkable_kernel_wake_reader(readToken);
  if (drained <= 0 && wokeWriter === 0 && wokeReaderLate === 0) {
    fail('nothing woke from the blocked run');
  }
  if (wokeWriter > 0 || wokeReaderLate > 0) {
    wakeCalls++;
  }
  childCode = child._forkable_kernel_resume();
  status = child._em_x11_child_status();
}

if (!readerServedByHook) {
  fail('the reader did not move inside the run the hook answered');
}
const parentCode = parent._em_x11_both_finish(childCode);
console.log(`both wakes parent ${parentCode} child ${childCode} polls ${polls}`);
