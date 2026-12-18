// Drives the relay read nonblocking demo.
//
// Four read requests cross the host in one run. The host answers minus one for
// the empty pipe twice and hands over two and three bytes on the other two. A
// nonblocking read returns on the first answer, so no request stays open and no
// process parks, and the run never reports a blocked state.

import createParent from './parent.mjs';

function fail(message) {
  console.log(`FAIL ${message}`);
  process.exit(1);
}

const parent = await createParent();
parent._em_x11_nb_start();
if (parent._em_x11_nb_status() !== 2) {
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

function inject(text) {
  const word = new TextEncoder().encode(text);
  parent.HEAPU8.set(word, parent._forkable_kernel_host_buffer());
  const written = parent._forkable_kernel_host_write(readToken, word.length);
  if (written !== word.length) {
    fail(`the parent pipe took ${written} bytes of ${text}`);
  }
  return word.length;
}

const parts = ['', 'he', '', 'llo', ''];

let childCode = child._em_x11_child_main(bytes.length);
let status = child._em_x11_child_status();
let round = 0;

while (status === 4) {
  const size = child._forkable_kernel_read_size();
  if (round >= parts.length) {
    fail('the program asked for more reads than the demo answers');
  }
  let answer;
  if (round === 4) {
    // Nothing is left in the pipe and the host reports the end of the stream.
    answer = 0;
  } else {
    if (parts[round] !== '') {
      inject(parts[round]);
    }
    answer = parent._forkable_kernel_host_read(readToken, size);
  }
  round++;
  if (answer > 0) {
    const source = parent._forkable_kernel_host_buffer();
    const target = child._forkable_kernel_read_address();
    child.HEAPU8.set(parent.HEAPU8.slice(source, source + answer), target);
  }
  child._forkable_kernel_read_complete(answer);
  childCode = child._forkable_kernel_resume();
  status = child._em_x11_child_status();
  if (status === 7) {
    fail('a nonblocking read parked the process');
  }
}

const parentCode = parent._em_x11_nb_finish(childCode);
console.log(`relay nonblock parent ${parentCode} child ${childCode}`);
