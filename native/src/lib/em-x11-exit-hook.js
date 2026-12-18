/* em-x11 exit hook — post-js that closes the exiting module's connection so
 * the host tears down its windows and pushes DestroyNotify to cross-conn
 * parents (twm) before the wasm module unwinds.
 *
 * In JSPI builds, Emscripten instantiates the wasm module before post-js
 * runs, so wasmImports._exit/exit are already captured by the wasm instance
 * and cannot be patched.  The JS-library _exit override is also dead —
 * Emscripten 5.0.3 hardcodes `var _exit = exitJS;` after library insertion,
 * overwriting whatever the library defined.  The C-side --wrap=_exit
 * (fork.c) is never reached because C exit() calls wasmImports.exit
 * directly, never touching the C _exit() symbol.
 *
 * Module.onExit is the interceptable point. The display bridge keeps the
 * connection id in a JS-library local, which post-js cannot see, so
 * open_display mirrors the id to Module['emX11ConnId'] and close_display
 * clears it. That lets this hook close exactly the exiting client, not every
 * connection in a multi-client page. */

(function() {
  Module['onExit'] = function(code) {
    var host = Module['emX11Host'];
    var connId = Module['emX11ConnId'] || 0;
    if (host && connId !== 0) {
      host.closeDisplay(connId);
      Module['emX11ConnId'] = 0;
    }
  };
})();
