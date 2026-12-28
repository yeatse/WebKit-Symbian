#!/usr/bin/env python3
"""Serves the page with scripts long enough for the bytecode cache."""
import argparse
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path


class Handler(SimpleHTTPRequestHandler):
    def do_GET(self):
        path = Path(self.translate_path(self.path))
        if path.suffix != ".js" or not path.is_file():
            super().do_GET()
            return
        body = path.read_bytes() + b"//" + b"-" * 4096
        self.send_response(200)
        self.send_header("Content-Type", "text/javascript")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "max-age=3600")
        self.end_headers()
        self.wfile.write(body)


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--host", default="127.0.0.1")
parser.add_argument("--port", type=int, default=8783)
args = parser.parse_args()
directory = str(Path(__file__).parent)
ThreadingHTTPServer((args.host, args.port), lambda *a: Handler(*a, directory=directory)).serve_forever()
