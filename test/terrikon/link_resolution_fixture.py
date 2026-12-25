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
case = os.environ["TERRIKON_RESOLUTION_CASE"]
assert args[-2:] == ["--batch-file", "-"]
address = sys.stdin.readline().rstrip("\n")
assert not sys.stdin.read()
assert not any("example.invalid" in arg or "fixture-password" in arg for arg in args)
if case == "stdin-credentials":
    assert address == "https://fixture-user:fixture-password@example.invalid/fixture?token=fixture-token"
    assert not any("fixture-token" in arg or "fixture-user" in arg for arg in args)
    print(json.dumps({"extractor": "fixture", "url": "https://example.invalid/stream"}))
    sys.exit(0)
assert address == "https://example.invalid/fixture"
if case == "lazy30":
    assert "--flat-playlist" in args
    entries = [{"_type": "url", "ie_key": "Youtube", "url": f"video{i:06d}",
                "title": f"Item {i}"} for i in range(30)]
    entries[4] = None
    print(json.dumps({"_type": "playlist", "playlist_count": 30, "entries": entries}))
    sys.exit(0)
if case == "lazy-delegated":
    if "--flat-playlist" in args:
        print(json.dumps({"_type": "url", "url": "https://example.invalid/page"}))
    else:
        print(json.dumps({"extractor": "fixture", "url": "https://example.invalid/stream"}))
    with open(os.environ["TERRIKON_LAZY_CALLS"], "a") as out:
        print("flat" if "--flat-playlist" in args else "full", file=out)
    sys.exit(0)
if case == "lazy-unsupported":
    if "--flat-playlist" in args:
        print(json.dumps({"_type": "playlist", "entries": [{"_type": "url", "url": "rtmp://example.invalid/stream"}]}))
    else:
        print(json.dumps({"_type": "playlist", "entries": [
            {"extractor": "fixture", "title": "Part one", "url": "https://example.invalid/one"},
            {"extractor": "fixture", "title": "Part two", "url": "https://example.invalid/two"}]}))
    sys.exit(0)
if case == "extractor-error":
    print("test error https://example.invalid/fixture?sample=1", file=sys.stderr)
    sys.exit(1)
if case in ("playlist", "incomplete-playlist", "omitted-playlist", "nonzero-playlist",
            "empty-playlist", "oversize-playlist", "oversize-entries", "truncated-playlist"):
    entries = [
        {"extractor": "fixture", "title": "Part one", "url": "https://example.invalid/one"},
        {"extractor": "fixture", "title": "Part two", "url": "https://example.invalid/two"},
    ]
    expected = 2
    if case == "nonzero-playlist":
        assert "--ignore-errors" in args
    if case in ("incomplete-playlist", "nonzero-playlist"):
        entries[1] = None
    elif case == "omitted-playlist":
        expected = 3
    elif case == "empty-playlist":
        entries = [None, None]
    elif case == "oversize-playlist":
        expected = 101
    elif case == "oversize-entries":
        entries = entries * 50 + entries[:1]
        expected = 0
    result = json.dumps({"_type": "playlist", "playlist_count": expected, "entries": entries})
    if case == "truncated-playlist":
        print(result[:-2])
        sys.exit(1)
    print(result)
    sys.exit(1 if case == "nonzero-playlist" else 0)
if case == "nonzero-single":
    print(json.dumps({"extractor": "fixture", "url": "https://example.invalid/one"}))
    sys.exit(1)
if case in ("generic", "generic-key", "generic-embedded", "generic-hls",
            "generic-direct-hls", "generic-redirect-hls", "generic-page-hls",
            "generic-query", "generic-split", "supported"):
    extractor = {"extractor_key": "Generic"} if case == "generic-key" else {
        "extractor": "fixture" if case == "supported" else "generic"}
    source = address
    info = dict(extractor, title="fixture", url="https://example.invalid/stream",
                http_headers={"User-Agent": "fixture"})
    if case in ("generic", "generic-key"):
        info["url"] = source
    elif case in ("generic-hls", "generic-direct-hls"):
        info.update(protocol="m3u8_native", manifest_url=source if case == "generic-direct-hls"
                    else "https://example.invalid/embedded.m3u8",
                    url="https://example.invalid/variant.m3u8")
    elif case in ("generic-redirect-hls", "generic-page-hls"):
        # Generic extractor response for a redirect to an M3U manifest;
        # an embedded manifest keeps the containing page as webpage_url.
        manifest = "https://example.invalid/channels.m3u"
        info.update(protocol="m3u8_native", original_url=source,
                    webpage_url=manifest if case == "generic-redirect-hls" else source,
                    manifest_url=manifest, url="https://example.invalid/variant.m3u8")
    elif case == "generic-query":
        info["url"] = source + "?quality=1"
    elif case == "generic-split":
        info["requested_formats"] = [video("stream", 1280, 720), audio()]
    print(json.dumps(info))
    sys.exit(0)
with tempfile.NamedTemporaryFile(mode="w", suffix=".json", encoding="utf-8") as fixture:
    case = os.environ["TERRIKON_RESOLUTION_CASE"]
    json.dump({"id": case, "title": case, "extractor": "fixture", "formats": cases[case],
               "_type": "video"}, fixture)
    fixture.flush()
    sys.exit(subprocess.call([os.environ["TERRIKON_YTDLP"], "--ignore-config",
                              "--simulate", "--load-info-json", fixture.name, *args[:-2]]))
