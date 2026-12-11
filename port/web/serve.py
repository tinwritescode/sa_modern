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
import urllib.error
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, unquote, urlparse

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


def make_handler(
    build_dir: str,
    web_dir: str,
    assets_dir: str,
    manifest_bytes: bytes,
    cef_dir: str = None,
    public_dir: str = None,
    artwork_host: str = "127.0.0.1",
    artwork_port: int = 0,
    cdn_origin: str = "",
):
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, fmt, *args):
            pass

        def _send_file(self, full_path: str, immutable: bool = False):
            ctype, _ = mimetypes.guess_type(full_path)
            if full_path.endswith(".wasm"):
                ctype = "application/wasm"
            elif full_path.endswith(".js"):
                ctype = "application/javascript"
            elif not ctype:
                ctype = "application/octet-stream"

            rng = self.headers.get("Range")
            if rng and rng.startswith("bytes="):
                size = os.path.getsize(full_path)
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
                self.send_header("Cache-Control", "public, max-age=31536000, immutable" if immutable else "public, max-age=3600")
                self.send_header("Access-Control-Allow-Origin", "*")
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

            # Serve pre-compressed .br / .gz sidecars when client advertises Accept-Encoding
            ae = (self.headers.get("Accept-Encoding") or "").lower()
            serve_path = full_path
            encoding = None
            if "br" in ae and os.path.isfile(full_path + ".br"):
                serve_path = full_path + ".br"
                encoding = "br"
            elif "gzip" in ae and os.path.isfile(full_path + ".gz"):
                serve_path = full_path + ".gz"
                encoding = "gzip"

            size = os.path.getsize(serve_path)
            self.send_response(200)
            self.send_header("Content-Type", ctype)
            self.send_header("Accept-Ranges", "bytes")
            self.send_header("Content-Length", str(size))
            if encoding:
                self.send_header("Content-Encoding", encoding)
                self.send_header("Vary", "Accept-Encoding")
            if immutable:
                self.send_header("Cache-Control", "public, max-age=31536000, immutable")
            self.send_header("Access-Control-Allow-Origin", "*")
            self.end_headers()
            with open(serve_path, "rb") as f:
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

            if path == "/artwork" and artwork_port > 0:
                qs = parse_qs(urlparse(self.path).query)
                raw_url = (qs.get("url") or [""])[0]
                parsed = urlparse(raw_url)
                if parsed.scheme not in ("http", "https") or not parsed.path:
                    self.send_error(400)
                    return
                target = f"http://{artwork_host}:{artwork_port}{parsed.path}"
                if parsed.query:
                    target += f"?{parsed.query}"
                try:
                    req = urllib.request.Request(target, headers={"User-Agent": "SAMP/0.3"})
                    with urllib.request.urlopen(req, timeout=15) as resp:
                        body = resp.read(16 * 1024 * 1024 + 1)
                    if len(body) > 16 * 1024 * 1024:
                        self.send_error(413)
                        return
                    self.send_response(200)
                    self.send_header("Content-Type", "application/octet-stream")
                    self.send_header("Content-Length", str(len(body)))
                    self.send_header("Cache-Control", "public, max-age=3600")
                    self.end_headers()
                    self.wfile.write(body)
                except urllib.error.HTTPError as exc:
                    self.send_error(exc.code)
                except Exception:
                    self.send_error(502)
                return

            if path == "/assets/manifest.json":
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(manifest_bytes)))
                self.end_headers()
                self.wfile.write(manifest_bytes)
                return

            if path.startswith("/assets/"):
                if cdn_origin:
                    self.send_response(301)
                    self.send_header("Location", cdn_origin.rstrip("/") + path[len("/assets"):])
                    self.end_headers()
                    return
                rel = os.path.normpath(path[len("/assets/"):]).lstrip("/")
                full = os.path.join(assets_dir, rel)
                if os.path.commonpath([assets_dir, full]) == assets_dir and os.path.isfile(full):
                    self._send_file(full, immutable=True)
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
    ap.add_argument("--artwork-host", default="127.0.0.1", help="Upstream open.mp 0.3.DL artwork HTTP host")
    ap.add_argument("--artwork-port", type=int, default=0, help="Upstream open.mp 0.3.DL artwork HTTP port (0 disables /artwork)")
    ap.add_argument("--cdn-origin", default="", help="Optional CDN origin to 301-redirect immutable /assets/* requests")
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

    httpd = ThreadingHTTPServer(
        ("127.0.0.1", port),
        make_handler(
            build_dir, web_dir, assets_dir, manifest,
            cef_dir=cef_dir, public_dir=public_dir,
            artwork_host=args.artwork_host, artwork_port=args.artwork_port,
            cdn_origin=args.cdn_origin,
        ),
    )
    print(f"SERVING http://127.0.0.1:{port}/gta_sa.html (manifest {len(manifest)} bytes)", flush=True)
    httpd.serve_forever()


if __name__ == "__main__":
    main()
