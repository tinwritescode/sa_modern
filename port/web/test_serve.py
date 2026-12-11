#!/usr/bin/env python3
"""Self-check for port/web/serve.py (manifest indexing, HTTP 206 Range, 416, and /favicon.ico)."""
import json
import os
import tempfile
import threading
import unittest
import urllib.error
import urllib.request
from http.server import ThreadingHTTPServer

import serve


class ServeRangeTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.build_dir = os.path.join(self.tmp.name, "build")
        self.web_dir = os.path.join(self.tmp.name, "web")
        self.assets_dir = os.path.join(self.tmp.name, "assets")
        os.makedirs(self.build_dir)
        os.makedirs(self.web_dir)
        os.makedirs(os.path.join(self.assets_dir, "models"))
        os.makedirs(os.path.join(self.assets_dir, "movies"))

        with open(os.path.join(self.build_dir, "gta_sa.html"), "wb") as f:
            f.write(b"<html>ok</html>")
        with open(os.path.join(self.assets_dir, "models", "gta3.img"), "wb") as f:
            f.write(bytes(range(256)) * 4)  # 1024 bytes
        with open(os.path.join(self.assets_dir, "movies", "intro.mpg"), "wb") as f:
            f.write(b"skipme")

        manifest = serve.build_manifest(self.assets_dir)
        handler = serve.make_handler(self.build_dir, self.web_dir, self.assets_dir, manifest)
        self.port = serve.pick_free_port()
        self.srv = ThreadingHTTPServer(("127.0.0.1", self.port), handler)
        self.thread = threading.Thread(target=self.srv.serve_forever, daemon=True)
        self.thread.start()

    def tearDown(self):
        self.srv.shutdown()
        self.srv.server_close()
        self.tmp.cleanup()

    def test_manifest_and_range(self):
        base = f"http://127.0.0.1:{self.port}"
        with urllib.request.urlopen(f"{base}/assets/manifest.json") as r:
            self.assertEqual(r.status, 200)
            m = json.loads(r.read())
        rels = [e["p"] for e in m["files"]]
        self.assertIn("models/gta3.img", rels)
        self.assertNotIn("movies/intro.mpg", rels)

        req = urllib.request.Request(f"{base}/assets/models/gta3.img", headers={"Range": "bytes=10-19"})
        with urllib.request.urlopen(req) as r:
            self.assertEqual(r.status, 206)
            self.assertEqual(r.headers["Content-Range"], "bytes 10-19/1024")
            self.assertEqual(r.read(), bytes(range(10, 20)))

        bad = urllib.request.Request(f"{base}/assets/models/gta3.img", headers={"Range": "bytes=9999-10000"})
        with self.assertRaises(urllib.error.HTTPError) as ctx:
            urllib.request.urlopen(bad)
        self.assertEqual(ctx.exception.code, 416)

        with urllib.request.urlopen(f"{base}/favicon.ico") as r:
            self.assertEqual(r.status, 204)


if __name__ == "__main__":
    unittest.main()
