#!/usr/bin/env python3
"""Asset packaging & pre-compression helper for sa_modern Web CDN / Cache Storage deployment.
Generates a content-hashed manifest.json (compatible with opfs_range_fs.js and gtavlc-web CDN)
and optional pre-compressed .br / .gz sidecars for WASM/JS/manifest files.
"""
import argparse
import gzip
import hashlib
import json
import os
from typing import Optional

try:
    import brotli  # type: ignore
except ImportError:
    brotli = None

SKIP_TOP_DIRS = {"movies"}


def file_short_hash(path: str, size: int) -> str:
    h = hashlib.sha256()
    h.update(str(size).encode("ascii"))
    with open(path, "rb") as f:
        head = f.read(65536)
        h.update(head)
        if size > 65536:
            f.seek(max(0, size - 65536))
            h.update(f.read(65536))
    return h.hexdigest()[:10]


def build_pack_manifest(assets_dir: str, cdn_origin: str = "") -> dict:
    files = []
    agg = hashlib.sha256()
    for root, dirs, names in os.walk(assets_dir):
        rel_root = os.path.relpath(root, assets_dir).replace("\\", "/")
        if rel_root == ".":
            dirs[:] = [d for d in dirs if d.lower() not in SKIP_TOP_DIRS]
            rel_root = ""
        for name in sorted(names):
            if name.endswith((".br", ".gz")) or name == "manifest.json":
                continue
            rel = f"{rel_root}/{name}" if rel_root else name
            full = os.path.join(root, name)
            if os.path.isfile(full):
                size = os.path.getsize(full)
                fhash = file_short_hash(full, size)
                files.append({"p": rel, "s": size, "h": fhash})
                agg.update(f"{rel}:{size}:{fhash}\n".encode("utf-8"))
    files.sort(key=lambda x: x["p"].lower())
    manifest = {
        "version": agg.hexdigest()[:12],
        "files": files,
    }
    if cdn_origin:
        manifest["cdnOrigin"] = cdn_origin.rstrip("/")
    return manifest


def compress_file(src_path: str, write_gz: bool = True, write_br: bool = True) -> dict:
    with open(src_path, "rb") as f:
        raw = f.read()
    out = {"raw": len(raw)}
    if write_gz:
        gz_data = gzip.compress(raw, compresslevel=6)
        with open(src_path + ".gz", "wb") as f:
            f.write(gz_data)
        out["gz"] = len(gz_data)
    if write_br and brotli is not None:
        br_data = brotli.compress(raw, quality=6)
        with open(src_path + ".br", "wb") as f:
            f.write(br_data)
        out["br"] = len(br_data)
    return out


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--assets", required=True, help="GTA:SA assets directory")
    ap.add_argument("--out-manifest", required=True, help="Output manifest.json path")
    ap.add_argument("--build", default="", help="Optional Emscripten build dir to pre-compress gta_sa.wasm/js")
    ap.add_argument("--cdn-origin", default="", help="Optional CDN origin URL written into manifest.json")
    args = ap.parse_args()

    manifest = build_pack_manifest(os.path.abspath(args.assets), cdn_origin=args.cdn_origin)
    raw = json.dumps(manifest, separators=(",", ":")).encode("utf-8")
    os.makedirs(os.path.dirname(os.path.abspath(args.out_manifest)), exist_ok=True)
    with open(args.out_manifest, "wb") as f:
        f.write(raw)
    compress_file(args.out_manifest)
    print(f"Wrote manifest version={manifest['version']} ({len(manifest['files'])} files, {len(raw)} bytes)")

    if args.build:
        for fname in ("gta_sa.wasm", "gta_sa.js"):
            p = os.path.join(os.path.abspath(args.build), fname)
            if os.path.isfile(p):
                stats = compress_file(p)
                print(f"Compressed {fname}: {stats}")


if __name__ == "__main__":
    main()
