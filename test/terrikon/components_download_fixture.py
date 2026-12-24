#!/usr/bin/env python3
"""Loopback HTTPS fixture and wrappers for test_terrikon_components_download."""
import hashlib
import http.server
import io
import os
from pathlib import Path
import ssl
import sys
import tarfile
import time


def serve(root):
    def package(prefix):
        with io.BytesIO() as data:
            with tarfile.open(fileobj=data, mode="w:xz") as archive:
                for exe in ("ffmpeg", "ffprobe"):
                    blob = f"{prefix} {exe}".encode()
                    entry = tarfile.TarInfo(f"fixture/bin/{exe}")
                    entry.mode = 0o755
                    entry.size = len(blob)
                    archive.addfile(entry, io.BytesIO(blob))
            return data.getvalue()

    fixtures = (package("fixture"), package("candidate"))

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            phase = self.headers.get("X-Terrikon-Test", "")
            payload = fixtures[bool(phase)]
            if self.path == "/asset":
                blob = payload
            elif self.path == "/checksum":
                sig = ("0" * 64 if phase == "bad-checksum"
                       else hashlib.sha256(payload).hexdigest())
                blob = "".join(
                    f"{sig}  ffmpeg-master-latest-linux{arch}-gpl.tar.xz\n"
                    for arch in ("64", "arm64")
                ).encode()
            else:
                self.send_error(404)
                return
            self.send_response(200)
            self.send_header("Content-Length", str(len(blob)))
            self.end_headers()
            if self.path == "/asset":
                # Longer than the test's translated one-second max-time.
                if phase == "download":
                    (root / "phase-download").touch()
                    time.sleep(20)
                else:
                    time.sleep(1.3)
            try:
                self.wfile.write(blob)
            except (BrokenPipeError, ConnectionResetError, ssl.SSLError):
                pass

        def log_message(self, *_):
            pass

    with http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(root / "cert", root / "key")
        server.socket = ctx.wrap_socket(server.socket, server_side=True)
        (root / "port").write_text(str(server.server_port))
        server.serve_forever()


def check_stage():
    stage = Path.cwd()
    assert stage.name.startswith(".component-")
    assert stage.parent == Path(os.environ["XDG_DATA_HOME"]) / "terrikon" / "tools"


def curl(root, args):
    check_stage()
    # Model a helper that cannot decode non-ANSI argv paths. The actual
    # download below still uses real curl and verifies loopback TLS.
    assert [args[i + 1] for i, x in enumerate(args) if x == "-o"] == ["sha256", "download"]
    output = []
    port = (root / "port").read_text()
    phase = os.getenv("TERRIKON_FIXTURE_PHASE", "")
    while args:
        arg = args.pop(0)
        if arg == "--max-time":
            assert args.pop(0) == "300"
            output.extend([arg, "1"])
        elif arg.startswith("https://"):
            kind = "checksum" if arg.endswith("checksums.sha256") else "asset"
            output.extend(["--header", "X-Terrikon-Test: " + phase,
                           "--cacert", str(root / "cert"),
                           f"https://127.0.0.1:{port}/{kind}"])
        else:
            output.append(arg)
    os.execv(os.environ["TERRIKON_REAL_CURL"], [os.environ["TERRIKON_REAL_CURL"], *output])


if __name__ == "__main__":
    mode = sys.argv[1]
    root = Path(os.environ["TERRIKON_FIXTURE_ROOT"])
    if mode == "serve":
        serve(root)
    elif mode == "curl":
        curl(root, sys.argv[2:])
    elif mode == "tar":
        check_stage()
        assert sys.argv[2:] == ["-xf", "download", "-C", "unpacked"]
        if os.getenv("TERRIKON_FIXTURE_PHASE") == "tar":
            (root / "phase-tar").touch()
            time.sleep(20)
        os.execv(os.environ["TERRIKON_REAL_TAR"],
                 [os.environ["TERRIKON_REAL_TAR"], *sys.argv[2:]])
    else:
        sys.exit(2)
