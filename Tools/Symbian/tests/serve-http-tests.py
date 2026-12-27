#!/usr/bin/env python3
"""Local fixtures for http.html: codings, repeated fields, authentication, uploads."""
import argparse
import gzip
import hashlib
import http.server
import json
from pathlib import Path
import re
import time
from urllib.parse import parse_qs, urlsplit
import zlib

ROOT = Path(__file__).resolve().parent
TEXT = b"".join(b"%06d symbian\n" % i for i in range(20000))
# "brotli -q 5" of b"hello brotli\n", so the server needs no module for it.
BROTLI = bytes.fromhex("0f068068656c6c6f2062726f746c690a03")
NONCES = set()


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, format, *args):
        print(format % args, flush=True)

    def reply(self, body=b"", status=200, headers=()):
        self.send_response(status)
        if not any(name == "Transfer-Encoding" for name, _ in headers):
            self.send_header("Content-Length", str(len(body)))
        for name, value in headers:
            self.send_header(name, value)
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def do_POST(self):
        length = int(self.headers.get("Content-Length", -1))
        self.body = b""
        if length >= 0:
            self.body = self.rfile.read(length)
        elif self.headers.get("Transfer-Encoding", "").lower() == "chunked":
            while size := int(self.rfile.readline(), 16):
                self.body += self.rfile.read(size)
                self.rfile.readline()
            self.rfile.readline()
        self.do_GET()

    do_PUT = do_POST
    do_PATCH = do_POST
    do_DELETE = do_POST

    def digest(self):
        fields = dict(re.findall(r'(\w+)="?([^",]*)"?', self.headers.get("Authorization", "").partition(" ")[2]))
        if fields.get("nonce") not in NONCES:
            return False
        md5 = lambda text: hashlib.md5(text.encode()).hexdigest()
        secret = md5("user:here:pass")
        target = md5(f"{self.command}:{self.path}")
        return fields["response"] == md5(f"{secret}:{fields['nonce']}:{fields['nc']}:{fields['cnonce']}:auth:{target}")

    def do_HEAD(self):
        self.do_GET()

    def do_GET(self):
        url = urlsplit(self.path)
        query = parse_qs(url.query)
        path = url.path
        if path in ("/", "/http.html"):
            return self.reply((ROOT / "http.html").read_bytes(), headers=(("Content-Type", "text/html; charset=utf-8"),))
        if path == "/report":
            (self.server.reports / f"{time.time_ns()}-http.json").write_bytes(self.body)
            return self.reply()
        if path == "/coded":
            coding = query["as"][0]
            raw = zlib.compressobj(wbits=-15)
            body = {"gzip": lambda: gzip.compress(TEXT), "deflate": lambda: zlib.compress(TEXT),
                    "raw": lambda: raw.compress(TEXT) + raw.flush(),
                    "members": lambda: gzip.compress(TEXT[:100]) + gzip.compress(TEXT[100:]),
                    "br": lambda: BROTLI, "broken": lambda: b"\x1f\x8b\x08\x00" + b"\xff" * 64,
                    "none": lambda: TEXT}[coding]()
            name = {"raw": "deflate", "members": "gzip", "broken": "gzip"}.get(coding, coding)
            return self.reply(body, headers=() if coding == "none" else (("Content-Encoding", name),))
        if path == "/fields":
            return self.reply(headers=(("Set-Cookie", "a=1; Path=/"), ("Set-Cookie", "b=2; Path=/; SameSite=Lax"),
                                       ("Set-Cookie", "c=3; Path=/; HttpOnly; Expires=Fri, 01 Jan 2038 00:00:00 GMT"),
                                       ("Vary", "Accept"), ("Vary", "Origin"), ("X-Twice", "one"), ("X-Twice", "two"),
                                       ("Cache-Control", "no-store"), ("Cache-Control", "private")))
        if path == "/untyped":
            return self.reply(b"untyped")
        if path == "/basic":
            if self.headers.get("Authorization") == "Basic dXNlcjpwYXNz":
                return self.reply(b"basic ok")
            return self.reply(b"denied", 401, (("WWW-Authenticate", 'Basic realm="here"'),))
        if path == "/digest":
            if self.digest():
                return self.reply(b"digest ok")
            nonce = hashlib.md5(str(time.time_ns()).encode()).hexdigest()
            NONCES.add(nonce)
            return self.reply(b"denied", 401, (("WWW-Authenticate", f'Digest realm="here", qop="auth", nonce="{nonce}"'), ("WWW-Authenticate", 'Basic realm="here"')))
        if path == "/echo":
            return self.reply(json.dumps({"method": self.command, "size": len(getattr(self, "body", b"")),
                "sha": hashlib.sha256(getattr(self, "body", b"")).hexdigest(),
                "headers": {name.lower(): value for name, value in self.headers.items()}}).encode(),
                headers=(("Content-Type", "application/json"),))
        if path == "/until-close":
            self.close_connection = True
            self.send_response(200)
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(TEXT)
            return
        if path == "/cut":
            self.close_connection = True
            self.send_response(200)
            self.send_header("Content-Length", "1000")
            self.end_headers()
            self.wfile.write(b"short")
            return
        if path == "/pause":
            time.sleep(float(query["seconds"][0]))
            return self.reply(b"late")
        if path == "/empty":
            return self.reply(status=204)
        if path == "/failure":
            return self.reply(b"the body of a failure", 500)
        return self.reply(status=404)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=8771)
    parser.add_argument("--reports", type=Path, required=True)
    args = parser.parse_args()
    args.reports.mkdir(parents=True, exist_ok=True)
    server = http.server.ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    server.daemon_threads = True
    server.reports = args.reports
    print("READY", flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
