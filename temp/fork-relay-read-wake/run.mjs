// Drives the relay read wake demo.
//
// The new program asks its relayed descriptor for five bytes. The parent pipe is
// empty and still has a writer, so the host answers with minus one, which parks
// the blocking read. The run then reports that every process is waiting. The
// host puts the word into the parent pipe, wakes the reader with the pipe token
// and resumes the instance, which asks again and this time receives the bytes.

import createParent from './parent.mjs';

function fail(message) {
  console.log(`FAIL ${message}`);
  process.exit(1);
}

const parent = await createParent();
parent._em_x11_read_start();
if (parent._em_x11_read_status() !== 2) {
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

let readFd = -1;
let readToken = -1;
for (let index = 0; index < parent._forkable_kernel_exec_fd_count(); index++) {
  const fd = parent._forkable_kernel_exec_fd(index);
  const mode = parent._forkable_kernel_exec_fd_mode(index);
  const token = parent._forkable_kernel_exec_fd_token(index);
  if (mode === 1) {
    child._forkable_kernel_attach_relay_read(fd, token);
    readFd = fd;
    readToken = token;
  }
  if (mode === 2) {
    child._forkable_kernel_attach_relay(fd, token);
  }
}
if (readFd < 0) {
  fail('the new program did not inherit a relayed read descriptor');
}

const block = [path, ...argumentVector, '', ...environment, '', ''].join('\0');
const bytes = new TextEncoder().encode(block);
child.HEAPU8.set(bytes, child._forkable_kernel_argument_block());

let childCode = child._em_x11_child_main(bytes.length);
let status = child._em_x11_child_status();
if (status !== 4) {
  fail(`the new program stopped with status ${status} instead of a read request`);
}
const wanted = child._forkable_kernel_read_size();
const empty = parent._forkable_kernel_host_read(readToken, wanted);
if (empty !== -1) {
  fail(`the parent pipe reported ${empty} bytes instead of an empty pipe`);
}
child._forkable_kernel_read_complete(-1);
childCode = child._forkable_kernel_resume();
status = child._em_x11_child_status();
if (status !== 7) {
  fail(`the parked read did not report a blocked run, status ${status}`);
}
console.log('relay read parked 1');

const word = new TextEncoder().encode('hello');
const head = new TextEncoder().encode('he');
const tail = new TextEncoder().encode('llo');

function inject(bytes) {
  parent.HEAPU8.set(bytes, parent._forkable_kernel_host_buffer());
  const written = parent._forkable_kernel_host_write(readToken, bytes.length);
  if (written !== bytes.length) {
    fail(`the parent pipe took ${written} bytes of ${bytes.length}`);
  }
}

function take(size) {
  const got = parent._forkable_kernel_host_read(readToken, size);
  if (got <= 0) {
    fail(`the parent pipe gave ${got} bytes for a request of ${size}`);
  }
  // read_complete expects the bytes in the live image already, so the host
  // copies them out of the parent buffer into the child address the request
  // named.
  const source = parent._forkable_kernel_host_buffer();
  const target = child._forkable_kernel_read_address();
  child.HEAPU8.set(parent.HEAPU8.slice(source, source + got), target);
  child._forkable_kernel_read_complete(got);
  return got;
}

// The first part of the word goes in and wakes the parked reader. The kernel
// takes it, keeps the request open and asks again for the three missing bytes,
// which is the line the run prints below.
inject(head);
const woken = child._forkable_kernel_wake_reader(readToken);
if (woken !== 1) {
  fail(`the parked reader woke ${woken} processes`);
}
childCode = child._forkable_kernel_resume();
status = child._em_x11_child_status();
if (status !== 4) {
  fail(`the woken reader did not ask again, status ${status}`);
}
if (child._forkable_kernel_read_size() !== word.length) {
  fail(`the first request asked for ${child._forkable_kernel_read_size()}`);
}
if (take(head.length) !== head.length) {
  fail('the first part did not reach the reader');
}
childCode = child._forkable_kernel_resume();
status = child._em_x11_child_status();
if (status !== 4) {
  fail(`the partial read did not stay open, status ${status}`);
}
const missing = child._forkable_kernel_read_size();
console.log(`relay read again ${missing}`);
if (missing !== tail.length) {
  fail(`the second request asked for ${missing} bytes`);
}
inject(tail);
if (take(tail.length) !== tail.length) {
  fail('the second part did not reach the reader');
}
childCode = child._forkable_kernel_resume();

const parentCode = parent._em_x11_read_finish(childCode);
console.log(`relay read parent ${parentCode} child ${childCode}`);
