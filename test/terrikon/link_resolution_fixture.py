#!/usr/bin/env python3
"""Pass actual resolver arguments to real yt-dlp without any network access."""
import json
import os
import subprocess
import sys
import tempfile


def video(ident, width, height, acodec="none", pref=0):
    return {"format_id": ident, "url": f"https://example.invalid/{ident}",
            "width": width, "height": height, "vcodec": "avc1.640028",
            "acodec": acodec, "ext": "mp4", "preference": pref}


def audio():
    return {"format_id": "a", "url": "https://example.invalid/a",
            "vcodec": "none", "acodec": "mp4a.40.2", "ext": "m4a"}


cases = {
    "vertical": [video("v608", 608, 1080), video("v1080", 1080, 1920),
                 video("v1440", 1440, 2560, pref=3), audio()],
    "landscape": [video("l720", 1280, 720), video("l1080", 1920, 1080),
                  video("l2160", 3840, 2160, pref=3), audio()],
    "combined": [video("c720", 1280, 720, "aac"), video("c1080", 1920, 1080, "aac"),
                 video("c2160", 3840, 2160, "aac", pref=3)],
    "over": [video("small", 2560, 1440, "aac"), video("large", 3840, 2160, "aac", pref=3)],
    "only": [video("one", 854, 480, "aac")],
}
args = sys.argv[1:]
assert args[-2:] == ["--", "https://example.invalid/fixture"]
case = os.environ["TERRIKON_RESOLUTION_CASE"]
if case in ("generic", "generic-key", "supported"):
    # Ordinary synthetic extractor responses. The generic URL and headers
    # differ on purpose; the player must keep the original Media instead.
    extractor = {"generic": {"extractor": "generic"},
                 "generic-key": {"extractor_key": "Generic"},
                 "supported": {"extractor": "fixture", "extractor_key": "Fixture"}}[case]
    print(json.dumps(dict(extractor, title="fixture", url="https://example.invalid/stream",
                          http_headers={"User-Agent": "fixture"})))
    sys.exit(0)
with tempfile.NamedTemporaryFile(mode="w", suffix=".json", encoding="utf-8") as fixture:
    case = os.environ["TERRIKON_RESOLUTION_CASE"]
    json.dump({"id": case, "title": case, "extractor": "fixture", "formats": cases[case],
               "_type": "video"}, fixture)
    fixture.flush()
    sys.exit(subprocess.call([os.environ["TERRIKON_YTDLP"], "--ignore-config",
                              "--simulate", "--load-info-json", fixture.name, *args[:-2]]))
