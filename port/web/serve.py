#!/usr/bin/env python3
"""Local HTTP Range server for sa_modern Web PoC.
Serves the Emscripten build directory at / and GTA:SA game assets at /assets/
(with HTTP 206 Partial Content support and auto-generated /assets/manifest.json).
Binds a random free ephemeral port by default (or --port).
"""
import argparse
import json
import mimetypes
import os
import random
import socket
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import unquote, urlparse

SKIP_TOP_DIRS = {"movies"}
SKIP_PREFIXES = ()


def build_manifest(assets_dir: str, include_streams: bool = False):
    files = []
    for root, dirs, names in os.walk(assets_dir):
        rel_root = os.path.relpath(root, assets_dir).replace("\\", "/")
        if rel_root == ".":
            dirs[:] = [d for d in dirs if d.lower() not in SKIP_TOP_DIRS]
            rel_root = ""
        for name in sorted(names):
            rel = f"{rel_root}/{name}" if rel_root else name
            low = rel.lower()
            if not include_streams and any(low.startswith(p) for p in SKIP_PREFIXES):
                continue
            full = os.path.join(root, name)
            if os.path.isfile(full):
                files.append({"p": rel, "s": os.path.getsize(full)})
    files.sort(key=lambda x: x["p"].lower())
    return json.dumps({"files": files}).encode("utf-8")


def pick_free_port():
    for _ in range(50):
        port = random.randint(20000, 59999)
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
            try:
                s.bind(("127.0.0.1", port))
                return port
            except OSError:
                continue
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def make_handler(build_dir: str, web_dir: str, assets_dir: str, manifest_bytes: bytes, cef_dir: str = None, public_dir: str = None):
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, fmt, *args):
            pass

        def _send_file(self, full_path: str):
            size = os.path.getsize(full_path)
            ctype, _ = mimetypes.guess_type(full_path)
            if full_path.endswith(".wasm"):
                ctype = "application/wasm"
            elif full_path.endswith(".js"):
                ctype = "application/javascript"
            elif not ctype:
                ctype = "application/octet-stream"

            rng = self.headers.get("Range")
            if rng and rng.startswith("bytes="):
                spec = rng[6:].split(",")[0].strip()
                s_str, e_str = spec.split("-", 1)
                start = int(s_str) if s_str else 0
                end = int(e_str) if e_str else size - 1
                end = min(end, size - 1)
                if start < 0 or start > end or start >= size:
                    self.send_response(416)
                    self.send_header("Content-Range", f"bytes */{size}")
                    self.end_headers()
                    return
                length = end - start + 1
                self.send_response(206)
                self.send_header("Content-Type", ctype)
                self.send_header("Accept-Ranges", "bytes")
                self.send_header("Content-Range", f"bytes {start}-{end}/{size}")
                self.send_header("Content-Length", str(length))
                self.send_header("Cache-Control", "public, max-age=3600")
                self.end_headers()
                with open(full_path, "rb") as f:
                    f.seek(start)
                    rem = length
                    while rem > 0:
                        chunk = f.read(min(262144, rem))
                        if not chunk:
                            break
                        self.wfile.write(chunk)
                        rem -= len(chunk)
                return

            self.send_response(200)
            self.send_header("Content-Type", ctype)
            self.send_header("Accept-Ranges", "bytes")
            self.send_header("Content-Length", str(size))
            self.end_headers()
            with open(full_path, "rb") as f:
                while True:
                    chunk = f.read(262144)
                    if not chunk:
                        break
                    self.wfile.write(chunk)

        def do_GET(self):
            path = unquote(urlparse(self.path).path)
            if path == "/favicon.ico":
                self.send_response(204)
                self.end_headers()
                return
            if path in ("/", "/index.html"):
                path = "/gta_sa.html"

            if path == "/assets/manifest.json":
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(manifest_bytes)))
                self.end_headers()
                self.wfile.write(manifest_bytes)
                return

            if path.startswith("/assets/"):
                rel = os.path.normpath(path[len("/assets/"):]).lstrip("/")
                full = os.path.join(assets_dir, rel)
                if os.path.commonpath([assets_dir, full]) == assets_dir and os.path.isfile(full):
                    self._send_file(full)
                    return
                if not public_dir:
                    self.send_error(404)
                    return

            if cef_dir and path.startswith("/cef/"):
                rel = os.path.normpath(path[len("/cef/"):]).lstrip("/")
                full = os.path.join(cef_dir, rel)
                if os.path.commonpath([cef_dir, full]) == cef_dir and os.path.isfile(full):
                    self._send_file(full)
                    return
                self.send_error(404)
                return

            rel = os.path.normpath(path.lstrip("/"))
            bases = [build_dir, web_dir]
            if public_dir:
                bases.append(public_dir)
            for base in bases:
                full = os.path.join(base, rel)
                if os.path.commonpath([base, full]) == base and os.path.isfile(full):
                    self._send_file(full)
                    return
            self.send_error(404)

    return Handler


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", required=True)
    ap.add_argument("--web", required=True)
    ap.add_argument("--assets", required=True)
    ap.add_argument("--cef-dir", default="", help="Optional directory of CEF UI pages served at /cef/")
    ap.add_argument("--public-dir", default="", help="Optional static public root (serves /cef/, /skins/, /logo.png, etc.)")
    ap.add_argument("--port", type=int, default=0)
    ap.add_argument("--include-streams", action="store_true")
    args = ap.parse_args()

    build_dir = os.path.abspath(args.build)
    web_dir = os.path.abspath(args.web)
    assets_dir = os.path.abspath(args.assets)
    cef_dir = os.path.abspath(args.cef_dir) if args.cef_dir else None
    public_dir = os.path.abspath(args.public_dir) if args.public_dir else None
    manifest = build_manifest(assets_dir, include_streams=args.include_streams)
    port = args.port or pick_free_port()

    httpd = ThreadingHTTPServer(("127.0.0.1", port), make_handler(build_dir, web_dir, assets_dir, manifest, cef_dir, public_dir))
    print(f"SERVING http://127.0.0.1:{port}/gta_sa.html (manifest {len(manifest)} bytes)", flush=True)
    httpd.serve_forever()


if __name__ == "__main__":
    main()
