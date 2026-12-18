// Drives the shell demo.
//
// The shell instance hands itself to the script runner. The runner starts
// stages, and a stage may be a program from the path table, so the host has to
// answer an exec at any depth. It reads the request from the slot that the
// kernel filled, starts the program in a new instance, carries relayed bytes
// between the two, and hands the exit code back to the instance that asked for
// it.
//
// A descriptor that crosses an exec is either a pipe relay or a handle for a
// named file, and both are resolved through a host table, so a program that
// starts a program keeps the pipes and the files of the instance above it.
//
// The kernel keeps eight exec slots, but the process table holds eight entries
// counting the root, so a script line can have seven programs out at once. This
// file therefore schedules sessions instead of running one child to completion
// before it looks at the next request. Every session is visited in turn, one
// host action each, so a parent that forks several program stages before any of
// them answers gets every slot filled and every program run.

import createShell from './shell.mjs';

const programModules = new Map([
  ['child', () => import('./child.mjs')],
  ['/bin/shout', () => import('./shout.mjs')],
  ['/bin/upper', () => import('./upper.mjs')],
  ['/bin/suffix', () => import('./suffix.mjs')],
  ['/bin/drain', () => import('./drain.mjs')],
  ['/bin/hold', () => import('./hold.mjs')],
  ['/bin/spawn', () => import('./spawn.mjs')],
  ['/bin/inner', () => import('./inner.mjs')],
  ['/bin/filenest', () => import('./filenest.mjs')],
  ['/bin/fileleaf', () => import('./fileleaf.mjs')],
  ['/bin/deep', () => import('./deep.mjs')],
  ['/bin/big', () => import('./big.mjs')],
  ['/bin/sink', () => import('./sink.mjs')],
  ['/bin/probe', () => import('./probe.mjs')],
]);

const sessions = [];
// A relay token is handed to the kernel by the host and is unique across every
// instance, so a descriptor that crosses a nested exec keeps one meaning. The
// value is the pipe end that finally owns the bytes, either a pipe of some
// instance or, after this table follows the chain, the same kind of entry.
const endpoints = new Map();
// A named file lives in the instance that opened it. A nested program gets a
// host handle for the slot, and this table says which instance and slot the
// handle stands for, so a read or a write goes straight to the owner.
const fileEndpoints = new Map();
let nextEndpointToken = 1;
let scriptSession = null;
let rootCode = null;
// The fourth instance reports its mask as an exit code, so the host prints it
// without reading the pipe the script owns. It also parks one relayed write, so
// the host prints how many times that instance waited for room.
let deepCode = null;
let deepPark = 0;

function fail(message) {
  console.log(`FAIL ${message}`);
  process.exit(1);
}

function sessionStatus(session) {
  return session.isShell
    ? session.instance._em_x11_shell_status()
    : session.instance._em_x11_program_status();
}

function readExecRequest(instance, slot) {
  const path = instance.UTF8ToString(
    instance._forkable_kernel_exec_slot_path(slot),
  );
  const argumentVector = [];
  for (
    let index = 0;
    index < instance._forkable_kernel_exec_slot_argc(slot);
    index++
  ) {
    argumentVector.push(
      instance.UTF8ToString(
        instance._forkable_kernel_exec_slot_argv(slot, index),
      ),
    );
  }
  const environment = [];
  for (
    let index = 0;
    index < instance._forkable_kernel_exec_slot_envc(slot);
    index++
  ) {
    environment.push(
      instance.UTF8ToString(instance._forkable_kernel_exec_slot_env(slot, index)),
    );
  }
  const descriptors = [];
  for (
    let index = 0;
    index < instance._forkable_kernel_exec_slot_fd_count(slot);
    index++
  ) {
    descriptors.push({
      fd: instance._forkable_kernel_exec_slot_fd(slot, index),
      mode: instance._forkable_kernel_exec_slot_fd_mode(slot, index),
      token: instance._forkable_kernel_exec_slot_fd_token(slot, index),
      offset: instance._forkable_kernel_exec_slot_fd_offset(slot, index),
      size: instance._forkable_kernel_exec_slot_fd_file_size(slot, index),
    });
  }
  return { path, argumentVector, environment, descriptors };
}

// Starts one program in a fresh instance. The instance runs until its first
// host request, and the session records how far it got.
async function startProgram(parentSession, request, slot) {
  const loadModule = programModules.get(request.path);
  if (!loadModule) {
    fail(`no module is mapped to ${request.path}`);
  }
  const { default: createProgram } = await loadModule();
  const instance = await createProgram();
  const files = [];
  const relays = new Set();
  // A program that the shell starts directly owns the name table, because the
  // names it creates are the ones every program below it uses. A program that
  // another program starts asks the host, whose table is the one the shell
  // started with.
  if (!parentSession.isShell) {
    instance._forkable_kernel_enable_host_names(1);
  }
  for (const descriptor of request.descriptors) {
    // A named file slot belongs to the instance that opened it, so a descriptor
    // that carries one becomes a host handle. A handle that already came from
    // an outer exec is passed on, which keeps the chain of programs working.
    if (descriptor.mode === 5 || descriptor.mode === 6) {
      const endpoint =
        descriptor.mode === 5
          ? { session: parentSession, token: descriptor.token }
          : fileEndpoints.get(descriptor.token);
      if (!endpoint) {
        fail(`${request.path} inherits a file handle the host never handed out`);
      }
      const handle = nextEndpointToken++;
      fileEndpoints.set(handle, endpoint);
      instance._forkable_kernel_attach_file_remote(
        descriptor.fd,
        handle,
        descriptor.offset,
        descriptor.size,
      );
      endpoint.session.instance._forkable_kernel_host_file_hold(
        endpoint.token,
        1,
      );
      files.push(endpoint);
      continue;
    }
    // A descriptor whose token is a kernel pipe index names a pipe of the
    // instance that started this program. A descriptor the kernel marked as a
    // relay names a token this host already handed out, so its endpoint is one
    // lookup away. Either way the new instance gets a fresh host token, which
    // is what lets a program start a program and keep the pipe two levels up.
    let token = descriptor.token;
    if (descriptor.mode === 1 || descriptor.mode === 2) {
      token = nextEndpointToken++;
      endpoints.set(token, {
        session: parentSession,
        token: descriptor.token,
      });
    } else {
      const inherited = endpoints.get(descriptor.token);
      if (!inherited) {
        fail(`${request.path} inherits a relay the host never handed out`);
      }
      token = nextEndpointToken++;
      endpoints.set(token, inherited);
    }
    if (descriptor.mode === 2 || descriptor.mode === 3) {
      instance._forkable_kernel_attach_relay(descriptor.fd, token);
    } else {
      instance._forkable_kernel_attach_relay_read(descriptor.fd, token);
    }
    relays.add(token);
  }
  const block = [
    request.path,
    ...request.argumentVector,
    '',
    ...request.environment,
    '',
    '',
  ].join('\0');
  const bytes = new TextEncoder().encode(block);
  instance.HEAPU8.set(bytes, instance._forkable_kernel_argument_block());
  const session = {
    instance,
    parent: parentSession,
    slot,
    path: request.path,
    isShell: false,
    children: new Map(),
    files,
    relays,
    code: 0,
    finished: false,
  };
  session.code = instance._em_x11_program_main(bytes.length);
  sessions.push(session);
  if (parentSession.isShell) {
    scriptSession = session;
  }
  return session;
}

// A finished program reports its exit code to the slot it was started for. The
// parent instance stays in the process table, so the completion wakes the
// process that asked.
function completeSession(session) {
  session.finished = true;
  if (session.path === '/bin/deep') {
    deepCode = session.code;
    deepPark = session.instance._forkable_kernel_relay_stalls();
  }
  const parentSession = session.parent;
  if (parentSession === null) {
    fail('the shell finished without a handover');
  }
  parentSession.children.delete(session.slot);
  // A read that parked for a pipe this instance owns has no waiter left once
  // the reader is gone, and an owner with no waiter pays one test per write.
  for (const [endpoint, waiters] of readWaiters) {
    const kept = waiters.filter((waiter) => waiter.session !== session);
    if (kept.length === waiters.length) {
      continue;
    }
    if (kept.length > 0) {
      readWaiters.set(endpoint, kept);
    } else {
      readWaiters.delete(endpoint);
      endpoint.session.instance._forkable_kernel_unregister_host_reader(
        endpoint.token,
      );
    }
  }
  // A file handle the session held keeps the slot alive. The last release
  // happens here, so an unlink inside the nested program still reads back right,
  // and the slot frees when the nested program is done.
  for (const endpoint of session.files) {
    endpoint.session.instance._forkable_kernel_host_file_hold(
      endpoint.token,
      -1,
    );
  }
  if (parentSession.isShell) {
    if (parentSession.children.size > 0) {
      return;
    }
    rootCode = parentSession.instance._em_x11_shell_finish(session.code);
    parentSession.finished = true;
    return;
  }
  parentSession.instance._forkable_kernel_complete_exec_slot(
    session.slot,
    session.code,
  );
  parentSession.instance._forkable_kernel_resume();
}

// A name is visible to the program that created it and to the programs that
// program starts. The walk starts at the nearest ancestor and stops at the first
// table that has the name, so two programs that each create a private name do
// not see each other's. The shell instance has no table and is skipped.
function findNameInChain(session, name) {
  const bytes = new TextEncoder().encode(`${name}\0`);
  for (let ancestor = session.parent; ancestor !== null; ancestor = ancestor.parent) {
    if (ancestor.isShell) {
      continue;
    }
    ancestor.instance.HEAPU8.set(bytes, ancestor.instance._forkable_kernel_host_name());
    const slot = ancestor.instance._forkable_kernel_host_file_find();
    if (slot >= 0) {
      return { session: ancestor, slot };
    }
  }
  return null;
}

// A relayed read that found the pipe empty parks in the instance that reads,
// and the bytes are written in the instance that owns the pipe, which may be
// several execs up. The waiter is recorded against the endpoint, so the owner
// only has to say which token became readable. The host forwards that record to
// the instances that wait and never measures the pipe itself.
const readWaiters = new Map();

function addReadWaiter(endpoint, session, token) {
  let waiters = readWaiters.get(endpoint);
  if (!waiters) {
    waiters = [];
    readWaiters.set(endpoint, waiters);
  }
  for (const waiter of waiters) {
    if (waiter.session === session && waiter.token === token) {
      return;
    }
  }
  waiters.push({ session, token });
}

// The records an owner wrote during its last turn. Each one names a pipe that
// became readable or lost its last writer, so the instance that registered for
// that pipe is the one that wakes.
function drainHostWakes(session) {
  const instance = session.instance;
  const count = instance._forkable_kernel_host_wake_count();
  if (count <= 0) {
    return;
  }
  for (let index = 0; index < count; index++) {
    const ownerToken = instance._forkable_kernel_host_wake_token(index);
    for (const [endpoint, waiters] of readWaiters) {
      if (endpoint.session !== session || endpoint.token !== ownerToken) {
        continue;
      }
      for (const waiter of waiters.splice(0)) {
        if (waiter.session.finished) {
          continue;
        }
        if (waiter.session.instance._forkable_kernel_wake_reader(waiter.token) > 0) {
          waiter.session.code = waiter.session.instance._forkable_kernel_resume();
        } else {
          waiters.push(waiter);
        }
      }
      if (waiters.length === 0) {
        readWaiters.delete(endpoint);
        instance._forkable_kernel_unregister_host_reader(ownerToken);
      }
    }
  }
  instance._forkable_kernel_host_wake_reset();
}

// One host action for one session. The return value says whether the session
// did anything, so the round loop can tell a deadlock from a wait.
async function stepSession(session) {
  const instance = session.instance;
  // Every used slot without a session is a request the host has not started.
  // The last request the kernel reported is not enough, because a pump that
  // moved bytes can also make the parent take another exec, and the status is
  // already a later one by the time the host looks at it.
  let pending = -1;
  for (let slot = 0; slot < instance._forkable_kernel_exec_slot_count(); slot++) {
    if (
      instance._forkable_kernel_exec_slot_used(slot) &&
      !session.children.has(slot)
    ) {
      pending = slot;
      break;
    }
  }
  if (pending >= 0) {
    const request = readExecRequest(instance, pending);
    const child = await startProgram(session, request, pending);
    session.children.set(pending, child);
    // The calling process is parked in the exec state, but the rest of the
    // instance keeps running, so the host resumes it and the next request comes
    // from another process of the same pipeline.
    session.code = instance._forkable_kernel_resume();
    return true;
  }
  const status = sessionStatus(session);
  if (status === 3) {
    if (session.parent === null) {
      fail(`${session.path} asks the host for a relay with no parent instance`);
    }
    const size = instance._forkable_kernel_write_size();
    const address = instance._forkable_kernel_write_address();
    const token = instance._forkable_kernel_write_token();
    const payload = instance.HEAPU8.slice(address, address + size);
    // A nested program holds an endpoint recorded when this host handed its
    // token out, which may point at an instance two levels up, so the bytes go
    // to the instance that owns the pipe and not to the direct parent.
    const endpoint = endpoints.get(token);
    if (!endpoint) {
      fail(`${session.path} writes a relay the host never handed out`);
    }
    const owner = endpoint.session.instance;
    owner.HEAPU8.set(payload, owner._forkable_kernel_host_buffer());
    const accepted = owner._forkable_kernel_host_write(endpoint.token, size);
    if (accepted === 0) {
      // The pipe is full. The request parks on the relay wait queue, this
      // instance drains it, and the wake moves the writer back to the queue so
      // the next turn hands over the bytes that fit now.
      instance._forkable_kernel_write_complete(0);
      // The resume turns the parked request into a blocked status, so the next
      // round goes through the wait queue instead of sending the same bytes
      // again on a stale request.
      session.code = instance._forkable_kernel_resume();
      owner._forkable_kernel_resume();
      if (
        owner._forkable_kernel_pipe_space(endpoint.token) > 0 &&
        instance._forkable_kernel_wake_writer(token) > 0
      ) {
        session.code = instance._forkable_kernel_resume();
      }
      return true;
    }
    instance._forkable_kernel_write_complete(accepted);
    session.code = instance._forkable_kernel_resume();
    // The owner may be blocked on a local read of the pipe this write filled,
    // and the host call only queues that reader. Running the owner lets the
    // bytes move before the next round.
    if (endpoint.session !== session) {
      endpoint.session.instance._forkable_kernel_resume();
    }
    return true;
  }
  if (status === 4) {
    if (session.parent === null) {
      fail(`${session.path} asks the host for a relay with no parent instance`);
    }
    const size = instance._forkable_kernel_read_size();
    const address = instance._forkable_kernel_read_address();
    const token = instance._forkable_kernel_read_token();
    const endpoint = endpoints.get(token);
    if (!endpoint) {
      fail(`${session.path} reads a relay the host never handed out`);
    }
    const owner = endpoint.session.instance;
    let accepted = owner._forkable_kernel_host_read(endpoint.token, size);
    if (accepted < 0) {
      // An empty pipe with a live writer is not the end of the stream. The
      // request parks at the tail of the relay read queue, the owner is told to
      // record the token when the pipe turns readable, and this instance waits
      // for that record instead of asking the owner every round.
      instance._forkable_kernel_read_complete(-1);
      session.code = instance._forkable_kernel_resume();
      owner._forkable_kernel_register_host_reader(endpoint.token);
      addReadWaiter(endpoint, session, token);
      owner._forkable_kernel_resume();
      return true;
    }
    if (accepted > 0) {
      const staging = owner._forkable_kernel_host_buffer();
      const received = owner.HEAPU8.slice(staging, staging + accepted);
      instance.HEAPU8.set(received, address);
    }
    instance._forkable_kernel_read_complete(accepted);
    session.code = instance._forkable_kernel_resume();
    return true;
  }
  if (status === 8) {
    // The bytes live in the instance that opened the file. The owner does the
    // read at the offset this descriptor carries, and the answer ends the call.
    const size = instance._forkable_kernel_read_size();
    const address = instance._forkable_kernel_read_address();
    const offset = instance._forkable_kernel_file_read_offset();
    const token = instance._forkable_kernel_read_token();
    const endpoint = fileEndpoints.get(token);
    if (!endpoint) {
      fail(`${session.path} reads a file handle the host never handed out`);
    }
    const owner = endpoint.session.instance;
    const count = owner._forkable_kernel_host_file_read(
      endpoint.token,
      offset,
      size,
    );
    if (count > 0) {
      const staging = owner._forkable_kernel_host_buffer();
      const received = owner.HEAPU8.slice(staging, staging + count);
      instance.HEAPU8.set(received, address);
    }
    instance._forkable_kernel_file_read_complete(count);
    session.code = instance._forkable_kernel_resume();
    return true;
  }
  if (status === 9) {
    const size = instance._forkable_kernel_write_size();
    const address = instance._forkable_kernel_write_address();
    const offset = instance._forkable_kernel_file_write_offset();
    const token = instance._forkable_kernel_write_token();
    const payload = instance.HEAPU8.slice(address, address + size);
    const endpoint = fileEndpoints.get(token);
    if (!endpoint) {
      fail(`${session.path} writes a file handle the host never handed out`);
    }
    const owner = endpoint.session.instance;
    owner.HEAPU8.set(payload, owner._forkable_kernel_host_buffer());
    const count = owner._forkable_kernel_host_file_write(
      endpoint.token,
      offset,
      size,
    );
    instance._forkable_kernel_file_write_complete(count);
    session.code = instance._forkable_kernel_resume();
    return true;
  }
  if (status === 10) {
    // A name that is not in this program's own table. The host walks the chain
    // of ancestors, nearest first, and stops at the first table that has the
    // name. A name nobody has is created in the calling program, so it stays
    // private to that program and to the programs it starts.
    const name = instance.UTF8ToString(instance._forkable_kernel_host_name());
    const flags = instance._forkable_kernel_open_flags();
    const found = findNameInChain(session, name);
    if (found !== null) {
      const handle = nextEndpointToken++;
      const endpoint = { session: found.session, token: found.slot };
      fileEndpoints.set(handle, endpoint);
      found.session.instance._forkable_kernel_host_file_hold(found.slot, 1);
      session.files.push(endpoint);
      instance._forkable_kernel_open_complete(
        handle,
        found.session.instance._forkable_kernel_host_file_size(found.slot),
      );
    } else if ((flags & 3) !== 0) {
      instance.HEAPU8.set(new TextEncoder().encode(`${name}\0`), instance._forkable_kernel_host_name());
      const slot = instance._forkable_kernel_host_file_open(flags, 0);
      instance._forkable_kernel_open_local_complete(slot);
    } else {
      instance._forkable_kernel_open_complete(-1, 0);
    }
    session.code = instance._forkable_kernel_resume();
    return true;
  }
  if (status === 11) {
    // unlink removes the name in the nearest table that has it, so the program
    // that created it drops it for every descendant.
    const name = instance.UTF8ToString(instance._forkable_kernel_host_name());
    const found = findNameInChain(session, name);
    const result =
      found === null
        ? -1
        : found.session.instance._forkable_kernel_host_file_unlink();
    instance._forkable_kernel_unlink_complete(result);
    session.code = instance._forkable_kernel_resume();
    return true;
  }
  if (status === 7) {
    // A relayed write that found no room waits on the host until the instance
    // that owns the pipe drains it. The read side does not wake here, because
    // its wake comes from the owner record that drainHostWakes forwards.
    let woke = false;
    for (const token of session.relays) {
      const endpoint = endpoints.get(token);
      if (!endpoint) {
        continue;
      }
      const owner = endpoint.session.instance;
      owner._forkable_kernel_resume();
      if (
        owner._forkable_kernel_pipe_space(endpoint.token) > 0 &&
        instance._forkable_kernel_wake_writer(token) > 0
      ) {
        woke = true;
      }
    }
    if (woke) {
      session.code = instance._forkable_kernel_resume();
      return true;
    }
    return false;
  }
  if (session.children.size > 0) {
    return false;
  }
  // The root frame may have finished while a relay step pumped this instance,
  // so the exit code is read from the process table instead of the last call.
  session.code = instance._forkable_kernel_exit(1);
  completeSession(session);
  return true;
}

const shell = await createShell();
const rootSession = {
  instance: shell,
  parent: null,
  slot: 0,
  path: 'child',
  isShell: true,
  children: new Map(),
  files: [],
  code: 0,
  finished: false,
};
sessions.push(rootSession);
rootSession.code = shell._em_x11_shell_start();
if (shell._em_x11_shell_status() !== 2) {
  fail('the shell did not stop at the handover');
}

for (let round = 0; round < 4000 && rootCode === null; round++) {
  let progressed = false;
  for (let position = 0; position < sessions.length; position++) {
    const session = sessions[position];
    if (session.finished) {
      continue;
    }
    if (await stepSession(session)) {
      progressed = true;
    }
    // An instance that moved bytes wrote a record for the pipes that turned
    // readable, and the waiters of those pipes are the instances that read.
    drainHostWakes(session);
  }
  if (rootCode !== null) {
    break;
  }
  if (!progressed) {
    fail('every session is parked');
  }
}
if (rootCode === null) {
  fail('the shell script did not finish');
}

console.log(`exec slots peak ${scriptSession.instance._forkable_kernel_exec_slot_peak()}`);
// The relay counters live in the instance that parked the write, so they are
// summed over the sessions the script started.
let relayStalls = 0;
let relayWakes = 0;
for (const session of sessions) {
  if (session.isShell) {
    continue;
  }
  relayStalls += session.instance._forkable_kernel_relay_stalls();
  relayWakes += session.instance._forkable_kernel_relay_wakes();
}
console.log(`relay waits ${relayStalls} wakes ${relayWakes}`);
console.log(`fourth instance ${deepCode}`);
console.log(`fourth park ${deepPark}`);
console.log(`shell script ${rootCode}`);
