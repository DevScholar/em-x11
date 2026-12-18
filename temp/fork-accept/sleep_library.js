// The sleep hook the kernel calls when a timed wait is the only thing left to
// run. The kernel hands the remaining milliseconds to this function and the
// thread leaves the clock until the timer fires, which is the primitive a copied
// frame cannot provide on its own. Atomics.wait blocks the current thread, which
// node and a browser worker both allow, and returns early when the cell is
// notified, which is how an embedder with an out of band wake cuts the sleep
// short. A plain spin in the kernel is the fallback for a build without this
// library.
addToLibrary({
  microkernel_host_sleep_milliseconds: function (milliseconds) {
    if (!(milliseconds > 0)) {
      return;
    }
    if (typeof SharedArrayBuffer === 'undefined') {
      return;
    }
    const cell = new Int32Array(new SharedArrayBuffer(4));
    Atomics.wait(cell, 0, 0, milliseconds);
  },
});
