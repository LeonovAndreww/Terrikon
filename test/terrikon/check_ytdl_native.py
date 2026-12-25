#!/usr/bin/env python3
"""Native ytdl plugin regression; all media and metadata are on localhost.

Pass a built native test/terrikon/ytdl_native.c executable and an installed
yt-dlp path. VLC_PLUGIN_PATH must include the real ytdl, directory, WAV,
HTTP, raw audio and dummy output modules.
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

parser = argparse.ArgumentParser()
parser.add_argument("runner")
parser.add_argument("yt_dlp")
parser.add_argument("--skip-timeout", action="store_true")
parser.add_argument("--case", choices=("actual", "portrait", "audio", "video", "cancel", "timeout"))
args = parser.parse_args()
wav = bytes.fromhex("52494646a43e000057415645666d74201000000001000100401f0000803e00000200100064617461803e0000") + bytes(16000)
requests = []
class Handler(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass
    def do_HEAD(self):
        self.serve(False)
    def do_GET(self):
        self.serve(True)
    def serve(self, body):
        requests.append(self.path)
        if self.path == "/playlist":
            data = b'<html><title>Local</title><audio src="/page1.wav" controls></audio><audio src="/page2.wav" controls></audio></html>'
            mime = "text/html"
        elif self.path.endswith(".wav"):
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
thread = threading.Thread(target=server.serve_forever, daemon=True)
thread.start()
base = f"http://127.0.0.1:{server.server_port}"
try:
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        tool = root / "extractor"
        log = root / "calls"
        tool.write_text(r'''#!/usr/bin/env python3
import json, os, sys, subprocess, time
from urllib.parse import urlsplit
args = sys.argv[1:]
# Accept the previous implementation so old format choices can also be
# observed. The parent test asserts that the URL was not in argv.
private = args[-2:] == ["--batch-file", "-"]
url = sys.stdin.readline().rstrip("\n") if private else args[-1]
path = urlsplit(url).path
with open(os.environ["FIXTURE_CALLS"], "a") as out:
    print(json.dumps([path, private]), file=out)
mode = os.environ["FIXTURE_MODE"]
if mode == "actual":
    if private:
        result = subprocess.run([os.environ["FIXTURE_YTDLP"], "--ignore-config", "--no-cache-dir", *args],
                                input=url+"\n", text=True)
    else:
        result = subprocess.run([os.environ["FIXTURE_YTDLP"], "--ignore-config", "--no-cache-dir", *args])
    sys.exit(result.returncode)
if mode in ("cancel", "timeout"):
    time.sleep(60)
    sys.exit(1)
base = url.rsplit("/", 1)[0]
def fmt(name, width, height, acodec="aac", vcodec="h264", abr=100):
    return {"url":base+"/"+name+".wav", "width":width, "height":height,
            "acodec":acodec, "vcodec":vcodec, "abr":abr}
if mode == "portrait":
    formats = [fmt("small",608,1080),fmt("correct",1080,1920),fmt("large",1440,2560)]
elif mode == "audio":
    formats = [fmt("low",0,0,vcodec="none",abr=64),
               fmt("high",0,0,vcodec="none",abr=256)]
else:
    formats = [fmt("video",1280,720,acodec="none"),fmt("audio",0,0,vcodec="none")]
print(json.dumps({"title":"fixture", "formats":formats}))
''')
        tool.chmod(0o755)
        env = dict(os.environ, FIXTURE_CALLS=str(log), FIXTURE_YTDLP=os.path.abspath(args.yt_dlp),
                   NO_PROXY="127.0.0.1,localhost", no_proxy="127.0.0.1,localhost",
                   XDG_CONFIG_HOME=str(root / "config"), XDG_CACHE_HOME=str(root / "cache"))
        for key in ("http_proxy", "HTTP_PROXY", "https_proxy", "HTTPS_PROXY", "ALL_PROXY", "all_proxy"):
            env.pop(key, None)
        def run(mode, page, native_mode, expected):
            if args.case and args.case != mode:
                return
            requests.clear()
            log.unlink(missing_ok=True)
            subprocess.run([os.path.abspath(args.runner), base + page, str(tool), native_mode],
                           env=dict(env, FIXTURE_MODE=mode), check=True, timeout=40)
            calls = [json.loads(line) for line in log.read_text().splitlines()]
            for path in expected:
                assert path in requests, (mode, requests)
            assert all(private for _, private in calls), "extractor address was passed via argv"
            print(f"PASS {mode}: stdin and native lifecycle")
        run("actual", "/playlist", "playlist", ["/page1.wav", "/page2.wav"])
        run("portrait", "/portrait", "single", ["/correct.wav"])
        run("audio", "/audio", "single", ["/high.wav"])
        run("video", "/video", "single", ["/video.wav"])
        run("cancel", "/cancel", "cancel", [])
        if not args.skip_timeout:
            run("timeout", "/timeout", "timeout", [])
finally:
    server.shutdown()
    server.server_close()
