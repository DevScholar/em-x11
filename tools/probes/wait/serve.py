#!/usr/bin/env python3
"""Static file server for the wait probe, plus a POST endpoint the page
uses to report its verdict.

Virtual time in headless Chrome only advances the page's timers, so a
Worker's timers never fire and the worker suite stalls. The probe
therefore runs on real time and reports over HTTP instead of relying on
--dump-dom with a virtual time budget.
"""

import json
import os
import pathlib
import sys
import threading
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer

ROOT = pathlib.Path(__file__).resolve().parent
RESULT = pathlib.Path(os.environ.get("PROBE_RESULT", ROOT / "result.json"))
READY = threading.Event()


class Handler(SimpleHTTPRequestHandler):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory=str(ROOT), **kwargs)

    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(length)
        RESULT.write_bytes(body)
        self.send_response(204)
        self.end_headers()
        READY.set()

    def log_message(self, fmt, *args):
        pass


def main():
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8799
    RESULT.unlink(missing_ok=True)
    server = ThreadingHTTPServer(("127.0.0.1", port), Handler)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    if READY.wait(timeout=float(sys.argv[2]) if len(sys.argv) > 2 else 120.0):
        data = json.loads(RESULT.read_text())
        print("\n".join(data["lines"]))
        print("summary:", data["summary"])
        server.shutdown()
        sys.exit(0 if data["ok"] else 1)

    print("probe timed out without a result")
    server.shutdown()
    sys.exit(1)


if __name__ == "__main__":
    main()
