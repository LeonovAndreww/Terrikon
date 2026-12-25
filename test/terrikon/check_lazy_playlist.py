#!/usr/bin/env python3
"""Use the real yt-dlp against a local 30-entry HTML playlist."""
import os
from pathlib import Path
import shlex
import tempfile
import subprocess
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

wav = bytes.fromhex("52494646a43e000057415645666d74201000000001000100401f0000803e00000200100064617461803e0000") + bytes(16000)
requests = []
class Handler(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass
    def do_HEAD(self):
        self.respond(False)
    def do_GET(self):
        self.respond(True)
    def respond(self, body):
        requests.append(self.path)
        if self.path == "/playlist":
            data = ("<html><title>Fixture</title>" +
                    "".join(f'<audio controls src="/entry{i}.wav"></audio>' for i in range(30)) +
                    "</html>").encode()
            mime = "text/html"
        elif self.path.endswith(".wav") and self.path != "/entry17.wav":
            data, mime = wav, "audio/wav"
        else:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", mime)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        if body:
            self.wfile.write(data)

server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
threading.Thread(target=server.serve_forever, daemon=True).start()
try:
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        wrapper = root / "yt-dlp"
        wrapper.write_text("#!/bin/sh\nexec " + shlex.quote(os.path.abspath(sys.argv[2]))
                           + ' --ignore-config --no-cache-dir "$@"\n')
        wrapper.chmod(0o755)
        env = dict(os.environ, TERRIKON_RESOLUTION_CASE="lazy-real",
                   TERRIKON_RESOLUTION_ADDRESS=f"http://127.0.0.1:{server.server_port}/playlist",
                   TERRIKON_YTDLP_WRAPPER=str(wrapper),
                   XDG_CONFIG_HOME=str(root / "config"), XDG_CACHE_HOME=str(root / "cache"),
                   NO_PROXY="127.0.0.1,localhost", no_proxy="127.0.0.1,localhost")
        for key in ("http_proxy", "HTTP_PROXY", "https_proxy", "HTTPS_PROXY", "ALL_PROXY", "all_proxy"):
            env.pop(key, None)
        start = time.monotonic()
        subprocess.run([sys.argv[1], "unused", "lazy-real"], check=True, env=env, timeout=35)
        assert requests == ["/playlist"], requests
        print(f"PASS 30 real flat playlist entries (including unavailable page), {time.monotonic()-start:.2f}s, {len(requests)} local requests")

finally:
    server.shutdown()
    server.server_close()
