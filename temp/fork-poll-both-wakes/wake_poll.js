// A JavaScript import the kernel can call between two of its own turns.
//
// A kernel built with FORKABLE_HOST_POLL references this function, so the
// linker keeps it. The host installs the callback on the module instance and
// queues a pid and a signal number, which the kernel turns into a pending
// signal for that process. A module without the callback returns zero.

addToLibrary({
  forkable_host_poll_signal: function () {
    var hook = Module['forkablePollRemoteSignal'];
    return typeof hook === 'function' ? hook() : 0n;
  },
});
