#!/usr/bin/env python3
"""Drive export status through the real Qt player and two generated inputs."""
import array
import json
from pathlib import Path
import socket
import subprocess
import sys
import time
from urllib.parse import unquote, urlsplit

root, stage = map(Path, sys.argv[1:3])
auto_port, rc_port = map(int, sys.argv[3:5])
mode = sys.argv[5]
sys.path.insert(0, str(root / "test/terrikon"))
from tk import send


def rpc(command):
    reply = json.loads(send(command, port=auto_port, timeout=5))
    assert not reply.get("error"), reply
    return reply


def until(condition, seconds=10):
    start = time.monotonic()
    recent = None
    while time.monotonic() - start < seconds:
        try:
            if result := condition():
                return result
        except (OSError, ValueError) as exc:
            recent = exc
        time.sleep(.035)
    raise RuntimeError(f"timed out: {condition.__name__}: {recent!r}")


def controls(fragment):
    return [i for i in rpc("items " + fragment).get("items", []) if fragment in i.get("text", "")]


def button(prefix):
    return next((item for item in controls(prefix) if "Button" in item["type"]), None)


def click(item):
    rpc(f"click ref:{item['ref']}")


def movie(letter):
    player = rpc("player")
    tail = ("/first/shared %2.mp4" if letter == "A" else "/second/shared %2.mp4") if mode == "same-name" else f"/{letter}.mp4"
    if unquote(urlsplit(player.get("uri", "")).path).endswith(tail) and player.get("seekable") and player.get("time", -1) >= 0:
        return player
    return None


def next_movie():
    with socket.create_connection(("127.0.0.1", rc_port), timeout=3) as conn:
        conn.sendall(b"next\n")
    until(lambda: movie("B"))


def begin_clip():
    assert not rpc("eval ClipSelection.active")["value"]
    rpc("key Alt+X")
    until(lambda: rpc("eval ClipSelection.active")["value"])


def end_clip():
    assert rpc("eval ClipSelection.active")["value"]
    rpc("key Alt+X")
    until(lambda: not rpc("eval ClipSelection.active")["value"])


def assert_tone(path, expected):
    raw = subprocess.check_output(["ffmpeg","-v","error","-ss","0.4","-i",str(path),"-t","0.4",
                                   "-map","0:a:0","-ac","1","-ar","8000","-f","s16le","-"], timeout=6)
    pcm = array.array("h", raw)
    actual = round(sum(x <= 0 < y for x,y in zip(pcm,pcm[1:]))*8000/len(pcm))
    assert abs(actual-expected) <= 7, (actual,expected)
    return actual


def clips_for(letter):
    stem = "shared %2" if mode == "same-name" else letter
    folder = stage / "media"
    if mode == "same-name":
        folder /= "first" if letter == "A" else "second"
    return sorted(folder.glob(f"{stem}_clip_*.mp4"))


def release(letter):
    (stage/f"{letter}.release").touch()


def check_header(fragment, name):
    def matching_header():
        return next((item for item in controls(fragment)
                     if item.get("text", "").startswith(fragment)), None)
    text = until(matching_header)
    assert name in text["text"], (fragment, name, text)
    return text["text"]


assert mode in {"baseline", "switch", "same-name", "range", "current", "reopen", "error", "copy"}
until(lambda: movie("A"))
begin_clip()
until(lambda: controls("Track 1"))
if mode == "copy":
    click(until(lambda: button("Copy")))
else:
    rpc("key Ctrl+Enter")
until(lambda: (stage/"A.encoder").is_file())
until(lambda: button("Cancel"))
if mode in {"baseline","switch","same-name","error","copy"}:
    next_movie()
    until(lambda: not rpc("eval ClipSelection.active")["value"])
    begin_clip()
elif mode=="reopen":
    bounds = [rpc(f"eval ClipSelection.{key}")["value"] for key in ("start", "end")]
    end_clip()
    begin_clip()
    rpc(f"eval ClipSelection.start = {bounds[0]}")
    rpc(f"eval ClipSelection.end = {bounds[1]}")
    assert bounds == [rpc(f"eval ClipSelection.{key}")["value"] for key in ("start", "end")]
elif mode=="range":
    old = rpc("eval ClipSelection.end")["value"]
    rpc("eval ClipSelection.end = 2")
    rpc(f"eval ClipSelection.end = {old}")
    assert abs(rpc("eval ClipSelection.end")["value"]-old) < .001
name = "shared %2.mp4" if mode == "same-name" else "A.mp4"
if mode in ("switch","same-name","error","copy"):
    # A key press on the newly opened clip must not replace the active job.
    rpc("key Ctrl+Enter")
    assert not (stage/"B.encoder").exists()
if mode in ("baseline","current"):
    assert not controls("Exporting earlier clip"), mode
else:
    print(check_header("Exporting earlier clip:", name), flush=True)
if mode == "error":
    (stage/"A.fail").touch()
release("A")

if mode == "error":
    until(lambda: controls("Controlled encoder failure"))
    assert not clips_for("A")
    assert not button("Show in folder")
elif mode == "copy":
    until(lambda: controls("Copied. Paste it into"))
    assert not button("Show in folder")
    copies = list((stage/"temp/terrikon-clips").glob("A_clip_*.mp4"))
    assert len(copies) == 1, copies
    print(f"Clipboard clip decodes as {assert_tone(copies[0],440)} Hz.", flush=True)
else:
    until(lambda: controls("Saved to"))
    outputs = clips_for("A")
    assert len(outputs)==1, outputs
    output=outputs[0]
    print(f"Output decoded: {assert_tone(output,440)} Hz; result named {output.name}",flush=True)
    assert button("Show in folder")

if mode in ("baseline","current"):
    assert not controls("Earlier clip:"), mode
else:
    print(check_header("Earlier clip:", name),flush=True)
if mode == "baseline":
    assert movie("B")
    print("Old build: B showed A's success without a source label.",flush=True)
if mode in ("switch","same-name","error"):
    # The new export should have a fresh origin; verify real B bytes.
    rpc("key Ctrl+Enter")
    until(lambda: (stage/"B.encoder").is_file())
    assert not controls("Exporting earlier clip") and not controls("Earlier clip:")
    release("B")
    until(lambda: controls("Saved to"))
    outputs = clips_for("B")
    assert len(outputs)==1, outputs
    print(f"New job owns its own result: {assert_tone(outputs[0],880)} Hz.",flush=True)
    assert not controls("Earlier clip:")
assert not tuple(stage.rglob(".terrikon-clip-*"))
print(f"PASS {mode}",flush=True)
