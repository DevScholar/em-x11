#!/usr/bin/env python3
"""Static server for the Tk dialog probe, plus the verdict endpoint.

The repo root is the document root so the page can load the wasm runtime
that was just built under apps/tcldide/build/artifacts. The page posts its
verdict to /__result, which lands next to this script. Headless Chrome's
virtual time does not drive WebAssembly workers reliably, so the run is on
real time and the server owns the timeout.
"""

import json
import mimetypes
import os
import pathlib
import sys
import threading
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[2]
RESULT = HERE / os.environ.get("PROBE_RESULT", "result.json")
READY = threading.Event()

mimetypes.add_type("application/wasm", ".wasm")
mimetypes.add_type("application/octet-stream", ".data")


class Handler(SimpleHTTPRequestHandler):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory=str(ROOT), **kwargs)

    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        RESULT.write_bytes(self.rfile.read(length))
        self.send_response(204)
        self.end_headers()
        READY.set()

    def end_headers(self):
        self.send_header("Cache-Control", "no-store")
        super().end_headers()

    def log_message(self, fmt, *args):
        pass


def main():
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8801
    timeout = float(sys.argv[2]) if len(sys.argv) > 2 else 180.0
    RESULT.unlink(missing_ok=True)
    server = ThreadingHTTPServer(("127.0.0.1", port), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    if READY.wait(timeout=timeout):
        data = json.loads(RESULT.read_text())
        print("\n".join(data["lines"]))
        print("summary:", data["summary"])
        server.shutdown()
        sys.exit(0 if data["ok"] else 1)
    print("tk probe timed out without a result")
    server.shutdown()
    sys.exit(1)


if __name__ == "__main__":
    main()
