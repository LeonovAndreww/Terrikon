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
import io
import wave
import re
import signal
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

parser = argparse.ArgumentParser()
parser.add_argument("runner")
parser.add_argument("yt_dlp")
parser.add_argument("--skip-timeout", action="store_true")
parser.add_argument("--case", choices=("actual", "portrait", "audio", "video", "cancel", "next", "timeout", "escaped", "lazy-queue", "split", "bad-audio"))
args = parser.parse_args()
wav = bytes.fromhex("52494646a43e000057415645666d74201000000001000100401f0000803e00000200100064617461803e0000") + bytes(16000)
requests = []
headers_seen = []
# A small video-only fixture and a separate silent PCM stream. The extractor
# metadata describes distinct HTTP headers for each selected format.
video = b""
audio_buffer = io.BytesIO()
with wave.open(audio_buffer, "wb") as output:
    output.setnchannels(1)
    output.setsampwidth(2)
    output.setframerate(8000)
    output.writeframes(bytes(8000 * 2 * 4))
audio = audio_buffer.getvalue()
if args.case in (None, "split", "bad-audio"):
    with tempfile.TemporaryDirectory() as temporary:
        fixture = Path(temporary) / "video.avi"
        subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi",
            "-i", "color=black:s=32x32:r=10:d=4", "-an", "-c:v", "rawvideo",
            "-pix_fmt", "yuv420p", str(fixture)], check=True)
        video = fixture.read_bytes()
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
        elif self.path in ("/video.avi", "/audio.wav", "/bad-audio.wav"):
            is_video = self.path == "/video.avi"
            expected = "TerrikonFixtureVideo" if is_video else "TerrikonFixtureAudio"
            referrer = "http://127.0.0.1/fixture-video" if is_video else "http://127.0.0.1/fixture-audio"
            if self.headers.get("User-Agent") != expected or self.headers.get("Referer") != referrer:
                self.send_error(403)
                return
            headers_seen.append((self.path, expected, referrer))
            if self.path == "/bad-audio.wav":
                self.send_error(404)
                return
            data, mime = (video, "video/x-msvideo") if is_video else (audio, "audio/wav")
        elif self.path.endswith(".wav") and self.path != "/missing.wav":
            data, mime = wav, "audio/wav"
        else:
            self.send_error(404)
            return
        match = re.fullmatch(r"bytes=(\d+)-(\d*)", self.headers.get("Range", ""))
        if match:
            first = int(match[1])
            last = min(len(data) - 1, int(match[2])) if match[2] else len(data) - 1
            if first > last:
                self.send_error(416)
                return
            self.send_response(206)
            self.send_header("Content-Range", f"bytes {first}-{last}/{len(data)}")
            data = data[first:last + 1]
        else:
            self.send_response(200)
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("Content-Type", mime)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        if body:
            try:
                self.wfile.write(data)
            except (BrokenPipeError, ConnectionResetError):
                pass

server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
thread = threading.Thread(target=server.serve_forever, daemon=True)
thread.start()
base = f"http://127.0.0.1:{server.server_port}"
try:
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        tool = root / "extractor with spaces"
        log = root / "calls"
        children = root / "children"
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
    print(json.dumps([path, private, args]), file=out)
mode = os.environ["FIXTURE_MODE"]
if mode in ("actual", "lazy-queue"):
    if private:
        result = subprocess.run([os.environ["FIXTURE_YTDLP"], "--ignore-config", "--no-cache-dir", *args],
                                input=url+"\n", text=True)
    else:
        result = subprocess.run([os.environ["FIXTURE_YTDLP"], "--ignore-config", "--no-cache-dir", *args])
    sys.exit(result.returncode)
if mode in ("cancel", "next", "timeout"):
    child = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(60)"])
    with open(os.environ["FIXTURE_CHILDREN"], "a") as out:
        print(child.pid, file=out)
    time.sleep(60)
    sys.exit(1)
base = url.rsplit("/", 1)[0]
def fmt(name, width, height, acodec="aac", vcodec="h264", abr=100):
    return {"url":base+"/"+name+".wav", "width":width, "height":height,
            "acodec":acodec, "vcodec":vcodec, "abr":abr}
if mode in ("split", "bad-audio"):
    video = {"url":base+"/video.avi", "vcodec":"rawvideo", "acodec":"none",
             "http_headers":{"User-Agent":"TerrikonFixtureVideo",
                             "Referer":"http://127.0.0.1/fixture-video"}}
    audio = {"url":base+("/bad-audio.wav" if mode == "bad-audio" else "/audio.wav"),
             "acodec":"pcm_s16le", "vcodec":"none",
             "http_headers":{"User-Agent":"TerrikonFixtureAudio",
                             "Referer":"http://127.0.0.1/fixture-audio"}}
    print(json.dumps({"title":"split fixture", "requested_formats":[video,audio],
                      "formats":[fmt("small",320,240),video,audio]}))
    sys.exit(0)
if mode in ("portrait", "escaped"):
    formats = [fmt("small",608,1080),fmt("correct",1080,1920),fmt("large",1440,2560)]
elif mode == "audio":
    formats = [fmt("low",0,0,vcodec="none",abr=64),
               fmt("high",0,0,vcodec="none",abr=256)]
else:
    formats = [fmt("video",1280,720,acodec="none"),fmt("audio",0,0,vcodec="none")]
if mode == "escaped":
    print(json.dumps(dict(formats[1], title="fixture", formats=formats)))
else:
    print(json.dumps({"title":"fixture", "formats":formats}))
''')
        tool.chmod(0o755)
        env = dict(os.environ, FIXTURE_CALLS=str(log), FIXTURE_CHILDREN=str(children), FIXTURE_YTDLP=os.path.abspath(args.yt_dlp),
                   NO_PROXY="127.0.0.1,localhost", no_proxy="127.0.0.1,localhost",
                   XDG_CONFIG_HOME=str(root / "config"), XDG_CACHE_HOME=str(root / "cache"),
                   XDG_DATA_HOME=str(root / "data"))
        installed = root / "data/terrikon/tools/yt-dlp"
        installed.parent.mkdir(parents=True)
        installed.symlink_to(tool)

        for key in ("http_proxy", "HTTP_PROXY", "https_proxy", "HTTPS_PROXY", "ALL_PROXY", "all_proxy"):
            env.pop(key, None)
        def run(mode, page, native_mode, expected):
            if args.case and args.case != mode:
                return
            requests.clear()
            headers_seen.clear()
            log.unlink(missing_ok=True)
            children.unlink(missing_ok=True)
            subprocess.run([os.path.abspath(args.runner), base + page,
                            "default" if native_mode in ("escaped", "lazy-queue", "split", "bad-audio") else str(tool), native_mode],
                           env=dict(env, FIXTURE_MODE=mode), check=True, timeout=55 if native_mode == "lazy-queue" else 40)
            calls = [json.loads(line) for line in log.read_text().splitlines()]
            for path in expected:
                assert path in requests, (mode, requests)
            assert all(private for _, private, _ in calls), "extractor address was passed via argv"
            if mode in ("split", "bad-audio"):
                assert all("--no-playlist" in flags and "bv*+ba/b" in flags
                           and "res:1080,ie_pref" in flags for _, _, flags in calls)
                assert any(path == "/video.avi" for path, _, _ in headers_seen)
                assert any(path == ("/audio.wav" if mode == "split" else "/bad-audio.wav")
                           for path, _, _ in headers_seen)
                if mode == "split":
                    assert len(calls) == 2, calls
            if mode in ("cancel", "next", "timeout"):
                assert children.exists(), "fixture extractor never spawned child"
                pids = [int(pid) for pid in children.read_text().splitlines()]
                def dead(pid):
                    try:
                        return Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()[0] == "Z"
                    except (FileNotFoundError, ProcessLookupError):
                        return True
                try:
                    until = time.monotonic() + 2
                    while not all(map(dead, pids)) and time.monotonic() < until:
                        time.sleep(.02)
                    assert all(map(dead, pids)), "extractor descendant survived cancellation"
                finally:
                    for pid in pids:
                        if not dead(pid):
                            os.kill(pid, signal.SIGKILL)
            print(f"PASS {mode}: stdin and native lifecycle")
        run("actual", "/playlist", "playlist", ["/page1.wav", "/page2.wav"])
        run("portrait", "/portrait", "single", ["/correct.wav"])
        run("audio", "/audio", "single", ["/high.wav"])
        run("video", "/video", "single", ["/video.wav"])
        run("cancel", "/cancel", "cancel", [])
        run("next", "/cancel", "next", ["/page1.wav"])
        run("escaped", "/portrait?sample=one%26two", "escaped", ["/correct.wav"])
        run("lazy-queue", "", "lazy-queue", ["/page1.wav", "/missing.wav", "/page2.wav"])
        run("split", "/split", "split", ["/video.avi", "/audio.wav"])
        run("bad-audio", "/bad-audio", "bad-audio", ["/video.avi", "/bad-audio.wav"])
        if not args.skip_timeout:
            run("timeout", "/timeout", "timeout", [])
finally:
    server.shutdown()
    server.server_close()
