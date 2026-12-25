#!/bin/sh
# Exercise the actual player callback against a loopback HTTP server.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
: "${VLC_BUILD:?set VLC_BUILD}"
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
${CXX:-c++} -std=c++17 -fPIC -Wall -Wextra -Werror -DHAVE_CONFIG_H \
    -I"$VLC_BUILD" -I"$VLC_BUILD/include" -I"$repo/include" -I"$repo/modules/gui/qt" \
    ${QT_CFLAGS:-$(pkg-config --cflags Qt6Core)} "$repo/test/terrikon/link_fallbacks.cpp" \
    -L"$VLC_BUILD/src" -Wl,-rpath,"$VLC_BUILD/src" -lvlccore \
    ${QT_LIBS:-$(pkg-config --libs Qt6Core)} -o "$scratch/check"
export VLC_PLUGIN_PATH="$VLC_BUILD/modules"
python3 - "$scratch/check" <<'PY'
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
import struct
import subprocess
import sys
import threading

samples = bytes(16000)
wave = b"RIFF" + struct.pack("<I", 36 + len(samples)) + b"WAVEfmt " + struct.pack(
    "<IHHIIHH", 16, 1, 1, 8000, 16000, 2, 16
) + b"data" + struct.pack("<I", len(samples)) + samples

class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path != "/radio":
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", "audio/wav")
        self.send_header("Content-Length", str(len(wave)))
        self.end_headers()
        self.wfile.write(wave)

server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
threading.Thread(target=server.serve_forever, daemon=True).start()
env = {key: value for key, value in os.environ.items() if not key.lower().endswith("_proxy")}
env["NO_PROXY"] = "127.0.0.1"
try:
    subprocess.run([sys.argv[1], f"http://127.0.0.1:{server.server_port}"],
                   env=env, check=True, timeout=45)
finally:
    server.shutdown()
    server.server_close()
PY
