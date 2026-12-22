#!/usr/bin/env python3
"""Exercise the real ClipExporter with deterministic video, sound and cues."""

from array import array
from fractions import Fraction
import hashlib
import json
import re
import shutil
import struct
import math
import os
import time
from pathlib import Path
import subprocess
import sys


WIDTH, HEIGHT = 160, 96
FRAME_BYTES = WIDTH * HEIGHT * 3 // 2


def command(*args, env=None):
    return subprocess.run(args, check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env).stdout


def ffmpeg(*args):
    result = subprocess.run(["ffmpeg", "-hide_banner", "-nostdin", "-v", "error",
                             "-xerror", "-filter_threads", "1", *args],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    assert result.returncode == 0 and not result.stderr, result.stderr.decode(errors="replace")
    return result.stdout


def probe(path, *args):
    return json.loads(command("ffprobe", "-v", "error", *args, "-of", "json", str(path)))


def generate(path, *, gop, open_gop=False, vfr=False, lossless=False, auxiliary=False,
             size="160x96", length=8, profile="high"):
    args = ["-f", "lavfi", "-i", f"testsrc2=size={size}:rate=25:d={length}"]
    if auxiliary:
        cues = path.with_suffix(".srt")
        cues.write_text("1\n00:00:00,600 --> 00:00:01,900\nBefore the cut\n\n"
                        "2\n00:00:03,200 --> 00:00:06,500\nAcross the end\n",
                        encoding="utf-8")
        args += ["-f", "lavfi", "-i",
                 f"aevalsrc=0.3*sin(2*PI*(310*t+20*t*t)):s=48000:d={length}",
                 "-f", "lavfi", "-i", f"sine=880:r=48000:d={length}",
                 "-i", str(cues), "-map", "0:v", "-map", "1:a", "-map", "2:a", "-map", "3:s",
                 "-c:a", "pcm_s16le", "-c:s", "srt"]
    if vfr:
        args += ["-vf", "select=not(eq(mod(n\\,7)\\,1)+eq(mod(n\\,11)\\,3))",
                 "-fps_mode", "vfr"]
    args += ["-c:v", "libx264", "-threads:v", "1", "-preset", "veryfast",
             "-profile:v", "high444" if lossless else profile, "-pix_fmt", "yuv420p",
             "-level:v", "3.1" if size == "160x96" else "4.1",
             "-g", str(gop), "-bf", "3",
             "-x264-params", f"keyint={gop}:scenecut=0:open-gop={int(open_gop)}",
             "-color_range", "tv", "-color_primaries", "bt709",
             "-colorspace", "bt709", "-color_trc", "bt709"]
    args += ["-qp", "0"] if lossless else ["-crf", "19"]
    ffmpeg(*args, str(path))


def frame_timing(path):
    frames = probe(path, "-select_streams", "v:0", "-show_frames",
                   "-show_entries", "frame=best_effort_timestamp_time,duration_time,pkt_duration_time,key_frame,pict_type")
    return [(Fraction(f["best_effort_timestamp_time"]),
             Fraction(f.get("duration_time", f.get("pkt_duration_time", "0"))),
             f["key_frame"] == 1, f["pict_type"]) for f in frames["frames"]]


def decode(path):
    raw = ffmpeg("-threads", "1", "-i", str(path), "-map", "0:v:0",
                 "-pix_fmt", "yuv420p", "-fps_mode", "passthrough", "-f", "rawvideo", "-")
    assert len(raw) % FRAME_BYTES == 0
    return [memoryview(raw)[i:i + FRAME_BYTES] for i in range(0, len(raw), FRAME_BYTES)]


def export(runner, workspace, source, name, start, end, *,
           preset="copy", cancel=False, tracks=None, merge=False, reencode_inexact=False,
           cancel_probe=None, env=None):
    output = workspace / name
    request = {"input": str(source), "output": str(output), "preset": preset,
               "start": float(start), "end": float(end), "cancel": cancel, "merge": merge,
               "reencodeInexact": reencode_inexact}
    if tracks is not None:
        request["tracks"] = tracks
    if cancel_probe is not None:
        request["cancelProbe"] = str(cancel_probe)
    cfg = workspace / "request.json"
    cfg.write_text(json.dumps(request), encoding="utf-8")
    result = json.loads(command(str(runner), str(cfg), env=env))
    assert result["progressValid"], result
    if result["ok"]:
        assert output.is_file() and Path(result["output"]) == output and result["progress"] == 1, result
    else:
        assert not output.exists(), result
    assert not list(workspace.glob(".terrikon-clip-*")), "Private work directory leaked"
    return output, result


def hashes(frames):
    return [hashlib.sha256(frame).hexdigest() for frame in frames]


def packet_probe(path, stream):
    return probe(path, "-select_streams", stream, "-show_packets", "-show_data_hash", "SHA256")["packets"]


def verify_case(runner, workspace, source, name, start, end, *, copied_min=0,
                lossless=False, first_copied=False, tracks=None, note=""):
    output, result = export(runner, workspace, source, name, start, end, tracks=tracks)
    assert result["ok"], (name, result)
    assert result["note"] == note, (name, note, result["note"])
    ffmpeg("-threads", "1", "-i", str(output), "-map", "0:v", "-map", "0:a?",
           "-f", "null", "-")

    source_frames = frame_timing(source)
    source_origin = Fraction(probe(source, "-show_entries", "format=start_time")["format"]["start_time"])
    selected = [i for i, (pts, _, _, _) in enumerate(source_frames)
                if start <= pts - source_origin < end]
    first = source_frames[selected[0]][0]
    last = selected[-1]
    cutoff = (source_frames[last + 1][0] if last + 1 < len(source_frames)
              else source_frames[last][0] + source_frames[last][1])
    dst_timing = frame_timing(output)
    assert len(dst_timing) == len(selected), (name, len(dst_timing), len(selected))
    for (pts, _, _, _), i in zip(dst_timing, selected):
        expected = source_frames[i][0] - first
        assert abs(pts - expected) <= Fraction(11, 10000), (name, pts, expected)
    duration = Fraction(probe(output, "-show_entries", "format=duration")["format"]["duration"])
    assert abs(duration - (cutoff - first)) <= Fraction(2, 1000), (name, duration, cutoff - first)

    original_frames = decode(source)
    actual_frames = decode(output)
    originals = [original_frames[i] for i in selected]
    before, after = hashes(originals), hashes(actual_frames)
    assert len(actual_frames) == len(originals)
    if lossless:
        assert before == after, (name, "lossless frame hash mismatch")
    if first_copied:
        assert before[0] == after[0], (name, "first frame should have been copied")
    changed = 0
    for expected, actual, a, b in zip(originals, actual_frames, before, after):
        if a == b:
            continue
        changed += 1
        # Ordinary AVC profiles don't support x264's lossless transform.
        # Verify each changed picture, including both edge pictures, against
        # the actual source picture in display order. Copied frames use SHA256.
        mse = sum((x - y) ** 2 for x, y in zip(expected, actual)) / len(actual)
        assert mse < 6, (name, "wrong picture or unexpectedly large loss", mse)

    src_packets = packet_probe(source, "v:0")
    src_hashes = {p["data_hash"] for p in src_packets}
    packets = packet_probe(output, "v:0")
    copied = sum(p["data_hash"] in src_hashes for p in packets)
    assert copied >= copied_min, (name, copied, copied_min)
    dts = [int(p["dts"]) for p in packets if "dts" in p]
    assert all(l < r for l, r in zip(dts, dts[1:])), name
    source_params = probe(source, "-select_streams", "v:0", "-show_streams")["streams"][0]
    params = probe(output, "-select_streams", "v:0", "-show_streams")["streams"][0]
    for key in ("profile", "level", "width", "height", "pix_fmt",
                "color_space", "color_transfer", "color_primaries", "color_range"):
        assert params.get(key) == source_params.get(key), (name, key, params.get(key), source_params.get(key))
    if output.suffix == ".mp4":
        assert params["codec_tag_string"] == "avc1", params
    print(f"{name}: {duration}s, {len(selected)} pictures, {copied} unchanged packets, "
          f"{changed} changed picture hashes")
    return output


def seconds(text):
    return Fraction(str(text))


def audio_samples(path, track):
    result = ffmpeg("-i", str(path), "-map", f"0:a:{track}", "-c:a", "pcm_s16le", "-f", "s16le", "-")
    return array("h", result)


def check_auxiliary(source, output, start, end):
    streams = probe(output, "-show_streams")["streams"]
    assert [s["codec_type"] for s in streams] == ["video", "audio", "subtitle"]
    subtitles = [p for p in packet_probe(output, "s:0") if int(p["size"]) > 2]
    assert len(subtitles) == 2, subtitles
    cues = ffmpeg("-i", str(output), "-map", "0:s:0", "-f", "srt", "-")
    assert b"Before the cut" in cues and b"Across the end" in cues, cues
    for cue, left, right in zip(subtitles, (start, seconds(3.2)), (seconds(1.9), end)):
        assert abs(Fraction(cue["pts_time"]) - (left - start)) <= seconds(.001), cue
        assert abs(Fraction(cue["duration_time"]) - (right - left)) <= seconds(.001), cue
    assert streams[1]["codec_name"] == ("aac" if output.suffix == ".mp4" else "flac")
    source_audio = audio_samples(source, 0)
    audio = audio_samples(output, 0)
    offset = int(start * 48000)
    expected_samples = int((end - start) * 48000)
    assert 0 <= len(audio) - expected_samples <= 1024, (len(audio), expected_samples)
    splice_samples = int((seconds(1.92) - start) * 48000)
    for pos in [512, splice_samples - 128, expected_samples // 3,
                expected_samples // 2, expected_samples - 1024]:
        window = audio[pos:pos + 256]
        def error(lag):
            expected = source_audio[offset + pos + lag:offset + pos + lag + len(window)]
            return sum((a - b) ** 2 for a, b in zip(window, expected)) / len(window)
        shift = min(range(-32, 33), key=error)
        assert abs(shift) <= 2 and math.sqrt(error(shift)) < 550, (output, pos, shift, error(shift))
    print(f"{output.name}: time-aligned audio and two clipped cues")


def check_picture_subtitles(runner, workspace, video):
    # A standards-shaped 2x2, one-colour PGS bitmap and a later clear.
    def segment(ticks, kind, content):
        return b"PG" + struct.pack(">IIBH", ticks, ticks, kind, len(content)) + content

    def composition(number, state, objects):
        return struct.pack(">HHBHBBBB", WIDTH, HEIGHT, 0x10, number, state, 0, 0, bool(objects)) + objects

    bitmap = workspace / "sign.sup"
    ticks = 90000
    pixels = b"\x01\x01\x00\x00" * 2
    bitmap.write_bytes(b"".join([
        segment(ticks, 0x16, composition(0, 0x80, struct.pack(">HBBHH", 0, 0, 0, 3, 3))),
        segment(ticks, 0x17, struct.pack(">BBHHHH", 1, 0, 0, 0, WIDTH, HEIGHT)),
        segment(ticks, 0x14, bytes((0, 0, 1, 235, 128, 128, 255))),
        segment(ticks, 0x15, b"\x00\x00\x00\xc0" + (len(pixels) + 4).to_bytes(3, "big")
                + struct.pack(">HH", 2, 2) + pixels),
        segment(ticks, 0x80, b""),
        segment(ticks * 2, 0x16, composition(1, 0, b"")),
        segment(ticks * 2, 0x80, b""),
    ]))
    cues = workspace / "picture-with-text.srt"
    cues.write_text("1\n00:00:00,600 --> 00:00:01,900\nBegins before the cut\n\n"
                    "2\n00:00:03,200 --> 00:00:05,500\nEnds after the cut\n",
                    encoding="utf-8")
    source = workspace / "picture-with-text.mkv"
    ffmpeg("-i", str(video), "-f", "sup", "-i", str(bitmap), "-i", str(cues),
           "-map", "0:v", "-map", "1:s", "-map", "2:s", "-c", "copy", str(source))
    source_streams = probe(source, "-select_streams", "s", "-show_streams")["streams"]
    assert [s["codec_name"] for s in source_streams] == ["hdmv_pgs_subtitle", "subrip"]
    assert len(packet_probe(source, "s:0")) >= 2

    for extension, codec in (("mp4", "mov_text"), ("mkv", "subrip")):
        out = verify_case(runner, workspace, source, f"omit-picture.{extension}",
                          seconds(1.2), seconds(4.12), copied_min=45,
                          note="Picture subtitles were left out of the clip.")
        tracks = probe(out, "-select_streams", "s", "-show_streams")["streams"]
        assert [s["codec_name"] for s in tracks] == [codec], tracks
        subtitles = [p for p in packet_probe(out, "s:0") if int(p["size"]) > 2]
        spans = [(Fraction(cue["pts_time"]), Fraction(cue["duration_time"])) for cue in subtitles]
        assert spans == [(seconds(0), seconds(.7)), (seconds(2), seconds(.92))], spans
        text = ffmpeg("-i", str(out), "-map", "0:s:0", "-f", "srt", "-")
        assert b"Begins before the cut" in text and b"Ends after the cut" in text


def check_overlapping_subtitles(runner, workspace, video):
    cues = workspace / "overlap.srt"
    cues.write_text("1\n00:00:00,700 --> 00:00:02,200\nFirst\n\n"
                    "2\n00:00:01,700 --> 00:00:03,800\nSecond\n\n"
                    "3\n00:00:05,000 --> 00:00:05,400\nOutside\n", encoding="utf-8")
    source = workspace / "overlap.mkv"
    ffmpeg("-i", str(video), "-i", str(cues), "-map", "0:v", "-map", "1:s", "-c", "copy",
           "-output_ts_offset", "3", str(source))
    assert probe(source, "-show_entries", "format=start_time")["format"]["start_time"] == "3.000000"
    assert len(packet_probe(source, "s:0")) == 3

    def run(name, preset, start, end, *, input_path=source, suggest_only=False):
        path = workspace / name
        request = workspace / "overlap-request.json"
        request.write_text(json.dumps({"input": str(input_path), "output": str(path), "preset": preset,
                                       "start": start, "end": end, "suggestOnly": suggest_only,
                                       "tracks": [{"index": 0, "enabled": False}]}), encoding="utf-8")
        reply = json.loads(command(str(runner), str(request)))
        if suggest_only:
            return reply["output"]
        assert reply["progressValid"], reply
        assert not list(workspace.glob(".terrikon-clip-*"))
        return reply

    for preset in ("copy", "quality"):
        reply = run(f"overlap-{preset}", preset, 1.2, 4.12)
        assert reply["ok"] and Path(reply["output"]).suffix == ".mkv", reply
        output = Path(reply["output"])
        cues_out = packet_probe(output, "s:0")
        spans = [(Fraction(p["pts_time"]), Fraction(p["duration_time"])) for p in cues_out]
        assert spans == [(seconds(0), seconds(1)), (seconds(.5), seconds(2.1))], (preset, spans)
        captions = ffmpeg("-i", str(output), "-map", "0:s:0", "-f", "srt", "-")
        assert b"First" in captions and b"Second" in captions and b"Outside" not in captions
        if preset == "copy":
            src_packets = {p["data_hash"] for p in packet_probe(source, "v:0")}
            assert sum(p["data_hash"] in src_packets for p in packet_probe(output, "v:0")) >= 45

        destination = workspace / f"chosen-{preset}.mp4"
        destination.write_bytes(b"old output")
        reply = run(destination.name, preset, 1.2, 4.12)
        assert not reply["ok"] and "MKV" in reply["error"] and "Overlapping" in reply["error"], reply
        assert destination.read_bytes() == b"old output"
        assert not list(workspace.glob(f"chosen-{preset}_*.mp4"))

        reply = run(f"outside-{preset}", preset, 4.8, 5.8)
        assert reply["ok"] and Path(reply["output"]).suffix == ".mp4", reply
        subtitles = packet_probe(Path(reply["output"]), "s:0")
        assert len([p for p in subtitles if int(p["size"]) > 2]) == 1, subtitles
    assert run("save-as-default", "copy", 1.2, 4.12, suggest_only=True).endswith(".mkv")

    # The last selected frame stays on screen until 1.72, so a cue
    # beginning at 1.70 survives a requested end of 1.69.
    clipped = run("frame-tail", "copy", 1.2, 1.69)
    assert clipped["ok"] and Path(clipped["output"]).suffix == ".mkv", clipped
    assert len(packet_probe(Path(clipped["output"]), "s:0")) == 2
    rejected = run("chosen-frame-tail.mp4", "copy", 1.2, 1.69)
    assert not rejected["ok"] and "Overlapping" in rejected["error"], rejected

    first = workspace / "first-alone.srt"
    first.write_text("1\n00:00:00,700 --> 00:00:02,200\nFirst\n", encoding="utf-8")
    second = workspace / "second-alone.srt"
    second.write_text("1\n00:00:01,700 --> 00:00:03,800\nSecond\n", encoding="utf-8")
    separate = workspace / "captions-on-separate-tracks.mkv"
    ffmpeg("-i", str(video), "-i", str(first), "-i", str(second),
           "-map", "0:v", "-map", "1:s", "-map", "2:s", "-c", "copy", str(separate))
    reply = run("two-tracks", "copy", 1.2, 4.12, input_path=separate)
    assert reply["ok"] and Path(reply["output"]).suffix == ".mp4", reply
    assert len(probe(Path(reply["output"]), "-select_streams", "s", "-show_streams")["streams"]) == 2
    print("Original and Re-encode use MKV only where subtitle intervals overlap")


def check_bounded_subtitle_probe(runner, workspace, video):
    source = workspace / "long-source.mkv"
    srt = workspace / "late.srt"
    srt.write_text("1\n00:10:59,000 --> 00:11:42,000\nLong cue before the cut\n\n"
                   "2\n00:11:42,000 --> 00:11:44,500\nAdjacent cue\n",
                   encoding="utf-8")
    ffmpeg("-stream_loop", "103", "-i", str(video), "-i", str(srt), "-map", "0:v",
           "-map", "1:s", "-c", "copy", "-output_ts_offset", "3.5", str(source))
    assert Fraction(probe(source, "-show_entries", "format=start_time")["format"]["start_time"]) == seconds(3.5)
    tools = workspace / "probe-window-tools"
    tools.mkdir()
    helper = tools / "ffprobe"
    helper.write_text(r"""#!/usr/bin/env python3
import json
import os
import subprocess
import sys
import time
if any("packet=stream_index,pts_time,duration_time" in arg for arg in sys.argv):
    with open(os.environ["LATE_PROBE_LOG"], "a") as log:
        print(json.dumps(sys.argv[1:]), file=log)
    if "-read_intervals" not in sys.argv or os.environ.get("LATE_PROBE_TIMEOUT") == "1":
        time.sleep(60)
    if os.environ.get("LATE_PROBE_INCOMPLETE") == "1":
        real = os.environ["LATE_PROBE_FFPROBE"]
        probe = subprocess.run([real, *sys.argv[1:]], check=True, capture_output=True)
        packets = json.loads(probe.stdout)
        packets["packets"].append({"stream_index": 1, "duration_time": "1.000"})
        print(json.dumps(packets))
        sys.exit(0)
real = os.environ["LATE_PROBE_FFPROBE"]
os.execv(real, [real, *sys.argv[1:]])
""")
    helper.chmod(0o755)
    converter = tools / "ffmpeg"
    converter.write_text(r"""#!/usr/bin/env python3
import json
import os
from pathlib import Path
import sys
if Path(sys.argv[-1]).name.startswith("subtitles"):
    with open(os.environ["LATE_CONVERT_LOG"], "a") as log:
        print(json.dumps(sys.argv[1:]), file=log)
real = os.environ["LATE_CONVERT_FFMPEG"]
os.execv(real, [real, *sys.argv[1:]])
""")
    converter.chmod(0o755)
    conversion_log = workspace / "late-conversion.log"
    log = workspace / "late-probe.log"
    env = {**os.environ, "PATH": str(tools) + os.pathsep + os.environ["PATH"],
           "LATE_PROBE_LOG": str(log), "LATE_PROBE_FFPROBE": shutil.which("ffprobe"),
           "LATE_CONVERT_LOG": str(conversion_log), "LATE_CONVERT_FFMPEG": shutil.which("ffmpeg")}
    params = {"input": str(source), "output": str(workspace / "late.mp4"), "preset": "copy",
              "start": 700, "end": 705, "tracks": [{"index": 0, "enabled": False}]}
    request = workspace / "late-request.json"

    def execute(current, flags):
        request.write_text(json.dumps(current), encoding="utf-8")
        return json.loads(command(str(runner), str(request), env=flags))

    # Native Matroska packet copy uses neither FFmpeg conversion nor MP4
    # timing analysis. It must keep the lead-in cue and clip its timestamps.
    copy = execute({**params, "output": str(workspace / "late-direct.mkv")}, env)
    assert copy["ok"], copy
    assert not conversion_log.exists() and not log.exists()
    direct = packet_probe(Path(copy["output"]), "s:0")
    assert [(Fraction(p["pts_time"]), Fraction(p["duration_time"])) for p in direct] == [
        (seconds(0), seconds(2)), (seconds(2), seconds(2.5))]
    assert b"Long cue before the cut" in ffmpeg(
        "-i", copy["output"], "-map", "0:s:0", "-f", "srt", "-")

    before = time.monotonic()
    reply = execute(params, env)
    elapsed = time.monotonic() - before
    assert reply["ok"] and reply["output"].endswith(".mp4"), reply
    assert reply["note"] == "", reply
    args = json.loads(log.read_text().splitlines()[0])
    first, last = (Fraction(n) for n in args[args.index("-read_intervals") + 1].split("%"))
    assert 0 < first < seconds(703.5) < seconds(708.5) < last
    assert last - first <= 105, (first, last)
    output = Path(reply["output"])
    first_pass = [p for p in packet_probe(output, "s:0") if int(p["size"]) > 2]
    assert [(Fraction(p["pts_time"]), Fraction(p["duration_time"])) for p in first_pass] == [
        (seconds(0), seconds(2)), (seconds(2), seconds(2.5))]
    assert b"Long cue before the cut" in ffmpeg("-i", str(output), "-map", "0:s:0", "-f", "srt", "-")

    def seeked_conversion():
        records = [json.loads(line) for line in conversion_log.read_text().splitlines()]
        assert len(records) == 1, records
        command = records[0]
        assert "-ss" in command and command.index("-ss") < command.index("-i"), (
            "Subtitle conversion did not seek before reading the input", command)
        assert Fraction(command[command.index("-ss") + 1]) == seconds(610), command
        assert "-copyts" in command, command

    seeked_conversion()

    conversion_log.unlink()
    quality = execute({**params, "output": str(workspace / "late-quality.mp4"), "preset": "quality"}, env)
    assert quality["ok"] and quality["note"] == "", quality
    seeked_conversion()
    quality_packets = [p for p in packet_probe(Path(quality["output"]), "s:0") if int(p["size"]) > 2]
    assert [(Fraction(p["pts_time"]), Fraction(p["duration_time"])) for p in quality_packets] == [
        (seconds(0), seconds(2)), (seconds(2), seconds(2.5))]

    # Matroska can seek ffprobe to an earlier subtitle index point than
    # FFmpeg's video seek. A found but potentially omitted cue is evidence
    # for the warning, even when it began well before the window.
    warning = "Some subtitle timing could not be verified."
    distant = workspace / "distant.srt"
    distant.write_text(srt.read_text().replace("00:10:59,000", "00:05:00,000"), encoding="utf-8")
    distant_source = workspace / "long-distant.mkv"
    ffmpeg("-i", str(source), "-i", str(distant), "-map", "0:v", "-map", "1:s", "-c", "copy",
           str(distant_source))
    conversion_log.unlink()
    distant_reply = execute({**params, "input": str(distant_source),
                             "output": str(workspace / "late-distant.mp4")}, env)
    assert distant_reply["ok"] and distant_reply["note"] == warning, distant_reply
    seeked_conversion()
    distant_text = ffmpeg("-i", distant_reply["output"], "-map", "0:s:0", "-f", "srt", "-")
    assert b"Adjacent cue" in distant_text, distant_text

    # A slow or unavailable overlap analysis is never proof that an MP4
    # cannot be made. Keep automatic and explicit MP4, but report uncertainty.
    uncertain = execute({**params, "output": str(workspace / "unknown-auto")},
                        {**env, "LATE_PROBE_TIMEOUT": "1"})
    assert uncertain["ok"] and uncertain["output"].endswith(".mp4"), uncertain
    assert uncertain["note"] == warning, uncertain
    incomplete = execute({**params, "output": str(workspace / "incomplete.mp4")},
                         {**env, "LATE_PROBE_INCOMPLETE": "1"})
    assert incomplete["ok"] and incomplete["note"] == warning, incomplete

    edge = workspace / "edge.srt"
    edge.write_text(srt.read_text().replace("00:10:59,000", "00:10:11,000"), encoding="utf-8")
    edge_source = workspace / "long-edge.mkv"
    ffmpeg("-i", str(source), "-i", str(edge), "-map", "0:v", "-map", "1:s",
           "-c", "copy", str(edge_source))
    for preset, extension in (("copy", "mp4"), ("copy", "mkv"), ("quality", "mp4"), ("quality", "mkv")):
        edged = execute({**params, "input": str(edge_source), "preset": preset,
                        "output": str(workspace / f"edge-{preset}.{extension}")}, env)
        assert edged["ok"] and edged["note"] == warning, edged
        assert b"Long cue before the cut" in ffmpeg(
            "-i", edged["output"], "-map", "0:s:0", "-f", "srt", "-")

    overlaps = workspace / "late-overlap.srt"
    overlaps.write_text(srt.read_text().replace("00:11:42,000 -->", "00:11:41,000 -->"), encoding="utf-8")
    overlap_source = workspace / "long-overlap.mkv"
    ffmpeg("-i", str(source), "-i", str(overlaps), "-map", "0:v", "-map", "1:s",
           "-c", "copy", str(overlap_source))
    protected = workspace / "late-overlap.mp4"
    protected.write_bytes(b"existing clip")
    reply = execute({**params, "input": str(overlap_source), "output": str(protected)}, env)
    assert not reply["ok"] and "Overlapping" in reply["error"], reply
    assert protected.read_bytes() == b"existing clip"
    print(f"Late probe searched {last - first}s of an 832s file; both conversions sought first "
          f"and clipped adjacent cues exactly; exact MP4 in {elapsed:.2f}s")


def check_multichannel_aac(runner, workspace, video):
    source = workspace / "surround-audio.mkv"
    args = ["-i", str(video)]
    for layout, channels in (("stereo", 2), ("5.1", 6), ("7.1", 8)):
        wave = "|".join(f".18*sin(2*PI*{440 + 31 * c}*t)" for c in range(channels))
        args += ["-f", "lavfi", "-i", f"aevalsrc={wave}:s=48000:c={layout}:d=5"]
    ffmpeg(*args, "-map", "0:v", "-map", "1:a", "-map", "2:a", "-map", "3:a",
           "-c:v", "copy", "-c:a", "pcm_s16le", str(source))
    assert [s["channels"] for s in probe(source, "-select_streams", "a", "-show_streams")["streams"]] == [2, 6, 8]

    # Run the real encoder; record the launched options since AAC can spend
    # less than its target on a simple signal.
    tools = workspace / "aac-tools"
    tools.mkdir()
    wrapper = tools / "ffmpeg"
    wrapper.write_text(r"""#!/usr/bin/env python3
import json
import os
import sys
with open(os.environ["AAC_TEST_LOG"], "a", encoding="utf-8") as log:
    print(json.dumps(sys.argv[1:]), file=log)
ffmpeg = os.environ["AAC_TEST_FFMPEG"]
os.execv(ffmpeg, [ffmpeg, *sys.argv[1:]])
""")
    wrapper.chmod(0o755)
    log = workspace / "aac-commands.jsonl"
    env = {**os.environ, "PATH": str(tools) + os.pathsep + os.environ["PATH"],
           "AAC_TEST_LOG": str(log), "AAC_TEST_FFMPEG": shutil.which("ffmpeg")}
    tracks = [{"index": 0, "volume": .75}, {"index": 1}, {"index": 2}]

    def rates():
        for args in (json.loads(line) for line in log.read_text().splitlines()):
            if "-c:a" in args and args[args.index("-c:a") + 1] == "aac":
                yield {flag: args[index + 1] for index, flag in enumerate(args)
                       if flag == "-b:a" or flag.startswith("-b:a:")}

    def check(name, preset, selected, expected_rates, expected_channels, *, mix=False, target=0):
        log.unlink(missing_ok=True)
        path = workspace / (name + ".mp4")
        request = workspace / "aac-request.json"
        params = {"input": str(source), "output": str(path), "preset": preset, "start": 0.6,
                  "end": 4.2, "tracks": selected, "merge": mix}
        if target:
            params["targetBytes"] = target
        request.write_text(json.dumps(params), encoding="utf-8")
        reply = json.loads(command(str(runner), str(request), env=env))
        assert reply["ok"] and reply["progressValid"], (name, reply)
        expected = {f"-b:a:{i}": f"{rate}k" for i, rate in enumerate(expected_rates)}
        actual = list(rates())
        assert actual and all(options == expected for options in actual), (name, actual, expected)
        streams = probe(path, "-select_streams", "a", "-show_streams")["streams"]
        assert [stream["channels"] for stream in streams] == expected_channels, (name, streams)
        assert all(stream["codec_name"] == "aac" for stream in streams), (name, streams)
        if target:
            assert path.stat().st_size <= target, (name, path.stat().st_size, target)

    check("original-aac", "copy", tracks, [160, 480, 640], [2, 6, 8])
    check("quality-aac", "quality", tracks, [160, 480, 640], [2, 6, 8])
    check("limited-aac", "size", tracks, [128, 384, 512], [2, 6, 8], target=1_100_000)
    check("mix-stereo-first", "copy", [tracks[0], tracks[2]], [160], [2], mix=True)
    check("mix-surround-first", "quality", [tracks[2], tracks[0]], [640], [8], mix=True)

    request = workspace / "measure-aac.json"
    params = {"input": str(source), "preset": "copy", "start": 0.6, "end": 4.2,
              "output": str(workspace / "estimated.mp4"), "mediaLength": 8,
              "tracks": tracks, "measureOnly": True}
    request.write_text(json.dumps(params), encoding="utf-8")
    measured = json.loads(command(str(runner), str(request), env=env))["bytes"]
    assert measured > sum([160, 480, 640]) * 125 * 3.6, measured

    # A size sample must encode the same AAC layout/rates as the final
    # export even when no audio track itself has been edited.
    log.unlink(missing_ok=True)
    params.update(preset="size", targetBytes=1_100_000, tracks=[{"index": i} for i in range(3)])
    request.write_text(json.dumps(params), encoding="utf-8")
    measured = json.loads(command(str(runner), str(request), env=env))["bytes"]
    assert 0 < measured < params["targetBytes"], measured
    assert list(rates()) == [{"-b:a:0": "128k", "-b:a:1": "384k", "-b:a:2": "512k"}]

    # Quality without gain or mix retains the source audio rather than
    # converting it solely to apply the bitrate policy.
    output, copied = export(runner, workspace, source, "copied-surround.mkv", 0.6, 4.2,
                            preset="quality", tracks=[{"index": 2}])
    assert copied["ok"]
    audio = probe(output, "-select_streams", "a", "-show_streams")["streams"][0]
    assert audio["codec_name"] == "pcm_s16le" and audio["channels"] == 8, audio
    print("Stereo, 5.1 and 7.1 AAC rates, size budget, mixing layouts and audio copy: passed")


def check_delayed_mix(runner, workspace, source_video):
    source = workspace / "delayed-sound.mkv"
    ffmpeg("-i", str(source_video), "-f", "lavfi", "-i", "sine=440:r=48000:d=8",
           "-itsoffset", "2.35", "-f", "lavfi", "-i", "sine=880:r=48000:d=5.65",
           "-map", "0:v", "-map", "1:a", "-map", "2:a", "-c:v", "copy", "-c:a", "pcm_s16le",
           str(source))
    output, reply = export(runner, workspace, source, "mixed-delayed.mkv", 1.2, 5.72,
                           merge=True, tracks=[{"index": 0}, {"index": 1}])
    assert reply["ok"], reply
    samples = audio_samples(output, 0)
    def amplitude(frequency, start):
        window = samples[int(start * 48000):int((start + .05) * 48000)]
        gain = 2 * math.pi * frequency / 48000
        real = sum(x * math.cos(i * gain) for i, x in enumerate(window))
        imaginary = sum(x * math.sin(i * gain) for i, x in enumerate(window))
        return 2 * math.hypot(real, imaginary) / len(window)
    assert amplitude(440, 0.5) > 3700
    assert amplitude(880, 1.07) < 100 and amplitude(880, 1.18) > 3700
    print("Delayed second track stayed delayed after mixing")

    for extension in ("mp4", "mkv"):
        output, result = export(runner, workspace, source, f"before-audio.{extension}",
                                seconds(.12), seconds(.52), tracks=[{"index": 1}])
        assert result["ok"], result
        assert len(frame_timing(output)) == 10, output
        assert all(s["codec_type"] != "audio" for s in probe(output, "-show_streams")["streams"])
    print("A track outside the range did not prevent export")


def check_styled_fallback(runner, workspace):
    script = workspace / "styled.ass"
    script.write_text(r"""[Script Info]
ScriptType: v4.00+
PlayResX: 160
PlayResY: 96

[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Sign,FreeSans,20,&H00AA00FF,&H0000FFFF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,1,2,10,10,10,1

[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
Dialogue: 0,0:00:00.10,0:00:00.40,Sign,,0,0,0,,Discard before
Dialogue: 3,0:00:00.70,0:00:01.50,Sign,Test,10,20,30,,{\pos(80,55)\k18}Song, one
Dialogue: 5,0:00:01.60,0:00:03.40,Sign,,0,0,0,,{\pos(90,10)\k10}Song, two
Dialogue: 0,0:00:02.10,0:00:02.40,Sign,,0,0,0,,Discard after
""", encoding="utf-8")
    font = Path(__file__).resolve().parents[2] / "share/skins2/fonts/FreeSans.ttf"
    source = workspace / "styled-fallback.mkv"
    ffmpeg("-f", "lavfi", "-i", "testsrc2=size=160x96:rate=25:d=5", "-i", str(script),
           "-map", "0:v", "-map", "1:s", "-c:v", "mpeg4", "-g", "25", "-c:s", "copy",
           "-metadata:s:s:0", "title=Signs", "-metadata:s:s:0", "language=jpn",
           "-disposition:s:0", "forced", "-attach", str(font),
           "-metadata:s:t:0", "filename=FreeSans.ttf",
           "-metadata:s:t:0", "mimetype=application/x-truetype-font", "-y", str(source))
    output, reply = export(runner, workspace, source, "kept-ass.mkv", 1, 2,
                           reencode_inexact=True)
    assert reply["ok"] and "animations" in reply["note"], reply
    streams = probe(output, "-show_streams", "-show_data_hash", "SHA256")["streams"]
    assert [s["codec_type"] for s in streams] == ["video", "subtitle", "attachment"], streams
    subs, attachment = streams[1:]
    assert subs["codec_name"] == "ass" and subs["disposition"]["forced"] == 1, subs
    tags = {k.lower(): v for k, v in subs["tags"].items()}
    assert tags.get("language") == "jpn" and tags.get("title") == "Signs", subs
    assert attachment["extradata_hash"] == "SHA256:" + hashlib.sha256(font.read_bytes()).hexdigest()
    text = ffmpeg("-i", str(output), "-map", "0:s:0", "-c:s", "copy", "-f", "ass", "-").decode()
    assert "Style: Sign,FreeSans,20" in text
    assert r"Dialogue: 3,0:00:00.00,0:00:00.50,Sign,Test,10,20,30,,{\pos(80,55)\k18}Song, one" in text
    assert r"Dialogue: 5,0:00:00.60,0:00:01.00,Sign,,0,0,0,,{\pos(90,10)\k10}Song, two" in text
    assert "Discard before" not in text and "Discard after" not in text
    output, reply = export(runner, workspace, source, "flattened-ass.mp4", 1, 2,
                           reencode_inexact=True)
    assert reply["ok"] and "does not keep ASS" in reply["note"], reply
    assert [s["codec_name"] for s in probe(output, "-select_streams", "s", "-show_streams")["streams"]] == ["mov_text"]
    print("ASS fallback: styling, tags, attachments and cue bounds kept in MKV; MP4 reports conversion")


def check_probe_cancellation(runner, workspace, source):
    tools = workspace / "slow-probe-tools"
    tools.mkdir(exist_ok=True)
    tool = tools / "ffprobe"
    tool.write_text(f"#!{sys.executable}\n"
                    "from pathlib import Path\n"
                    "import os, time\n"
                    "marker = Path(os.environ['CLIP_PROBE_PID'])\n"
                    "temporary = marker.with_suffix('.tmp')\n"
                    "temporary.write_text(str(os.getpid()))\n"
                    "temporary.replace(marker)\n"
                    "time.sleep(20)\n", encoding="utf-8")
    tool.chmod(0o700)
    for extension in ("mp4", "mkv"):
        marker = workspace / f"probe-{extension}.pid"
        marker.unlink(missing_ok=True)
        env = dict(os.environ, PATH=str(tools) + os.pathsep + os.environ["PATH"],
                   CLIP_PROBE_PID=str(marker))
        started = time.monotonic()
        _, reply = export(runner, workspace, source, f"cancel-probe.{extension}", 1, 2,
                          preset="quality", cancel_probe=marker, env=env)
        assert not reply["ok"] and reply["cancelledWhileWorking"], reply
        assert reply["error"] == "Cancelled." and time.monotonic() - started < 3, reply
        try:
            os.kill(int(marker.read_text()), 0)
        except ProcessLookupError:
            pass
        else:
            raise AssertionError("cancelled ffprobe was not reaped")
    _, reply = export(runner, workspace, source, "after-probe-cancel.mkv", 1, 2,
                      preset="quality")
    assert reply["ok"], reply
    print("MP4 capability and MKV subtitle probes cancel promptly; the next export succeeds")


def check_retry_policy(runner, workspace):
    area = workspace / "retry-policy"
    area.mkdir()
    source = area / "vp8.webm"
    ffmpeg("-f", "lavfi", "-i", "testsrc2=size=160x96:rate=25:d=4",
           "-c:v", "libvpx", "-g", "25", str(source))
    original = source.read_bytes()
    sentinel = b"existing output must be kept"

    # The chosen format is not compatible with the original stream.
    old_mp4 = area / "existing.mp4"
    old_mp4.write_bytes(sentinel)
    blocked = {"input": str(source), "output": str(old_mp4), "preset": "copy",
               "start": 1.05, "end": 3, "reencodeInexact": False}
    req = area / "request-policy.json"
    req.write_text(json.dumps(blocked))
    rejected = json.loads(command(str(runner), str(req)))
    assert not rejected["ok"] and "Use an MKV file" in rejected["error"], rejected
    assert old_mp4.read_bytes() == sentinel and not list(area.glob("existing_*.mp4"))
    encoded, allowed = export(runner, area, source, "allowed.mp4", 1.05, 3,
                              reencode_inexact=True)
    assert allowed["ok"] and "re-encoded" in allowed["note"], allowed
    assert probe(encoded, "-select_streams", "v", "-show_streams")["streams"][0]["codec_name"] != "vp8"
    copied, keyframe = export(runner, area, source, "keyframe.mkv", 1.05, 3)
    assert keyframe["ok"] and "keyframe" in keyframe["note"], keyframe
    assert probe(copied, "-select_streams", "v", "-show_streams")["streams"][0]["codec_name"] == "vp8"

    # A synthetic encoder makes overshoot and slow retry planning deterministic.
    # Only this test subprocess uses it; the stream-copy checks above used real FFmpeg.
    fake = r"""#!/usr/bin/env python3
import os
from pathlib import Path
import sys
import time
state = Path(os.environ["TEST_RETRY_STATE"])
first = state / "first"
mode = os.environ["TEST_RETRY_MODE"]
if "-encoders" in sys.argv:
    if first.exists() and mode == "cancel":
        (state / "retry-pid").write_text(str(os.getpid()))
        time.sleep(60)
    print(" V..... libx264 test fixture")
elif "-progress" in sys.argv:
    output = Path(sys.argv[-1])
    codec = sys.argv[sys.argv.index("-c:v") + 1]
    if codec == "copy":
        output.write_bytes(b"next export")
    elif not first.exists():
        output.write_bytes(b"x" * 1250000)
        # The real encoder capability cache keys by executable mtime.
        script = Path(__file__)
        stat = script.stat()
        os.utime(script, ns=(stat.st_atime_ns, stat.st_mtime_ns + 2000000000))
        first.touch()
    elif mode == "error":
        sys.exit(1)
    else:
        output.write_bytes(b"retry")
else:
    sys.exit(1)
"""
    for mode in ("cancel", "error", "success"):
        work = area / mode
        work.mkdir()
        tools = work / "bin"
        tools.mkdir()
        executable = tools / "ffmpeg"
        executable.write_text(fake)
        executable.chmod(0o755)
        env = {**os.environ, "TEST_RETRY_STATE": str(work), "TEST_RETRY_MODE": mode,
               "XDG_DATA_HOME": str(work / "data"), "PATH": str(tools) + os.pathsep + os.environ["PATH"]}
        output = work / "occupied.mkv"
        output.write_bytes(sentinel)
        request = {"input": str(source), "output": str(output), "preset": "size",
                   "targetBytes": 1000000, "start": 0.25, "end": 2.0}
        if mode == "cancel":
            request["cancelProbe"] = str(work / "retry-pid")
            request["next"] = {"input": str(source), "output": str(work / "next.mkv"),
                               "preset": "keyframe", "start": 0.25, "end": 2.0}
        cfg = work / "request.json"
        cfg.write_text(json.dumps(request))
        before = time.monotonic()
        results = [json.loads(line) for line in command(str(runner), str(cfg), env=env).splitlines()]
        assert output.read_bytes() == sentinel
        assert source.read_bytes() == original
        assert not list(work.glob(".terrikon-clip-*")), (mode, results)
        siblings = list(work.glob("occupied_*.mkv"))
        if mode == "cancel":
            assert len(results) == 2, results
            assert results[0]["error"] == "Cancelled." and results[0]["cancelledWhileWorking"], results
            assert time.monotonic() - before < 4, results
            pid = int((work / "retry-pid").read_text())
            assert not Path(f"/proc/{pid}").exists(), "Cancelled retry probe survived"
            assert results[1]["ok"] and (work / "next.mkv").read_bytes() == b"next export", results
            assert not siblings
        elif mode == "error":
            assert len(results) == 1 and not results[0]["ok"] and not siblings, results
        else:
            assert len(results) == 1 and results[0]["ok"] and len(siblings) == 1, results
            assert siblings[0].read_bytes() == b"retry"
    print("Retry cancellation, preserved destination, next export and no-reencode policy: passed")


def check_one_picture_quality(runner, workspace):
    source = workspace / "noisy-avc.mp4"
    ffmpeg("-f", "lavfi", "-i",
           "testsrc2=s=160x96:r=25:d=1,noise=alls=22:allf=t+u:all_seed=17",
           "-c:v", "libx264", "-threads:v", "1", "-pix_fmt", "yuv420p",
           "-preset", "veryfast", "-crf", "19", "-profile:v", "high", "-level:v", "3.1",
           "-g", "25", "-color_range", "tv", "-colorspace", "bt709", str(source))
    verify_case(runner, workspace, source, "noisy-one-picture.mp4",
                seconds(.32), seconds(.36))


def main(runner, workspace):
    closed = workspace / "closed.mp4"
    generate(closed, gop=50)
    assert any(frame[-1] == "B" for frame in frame_timing(closed))
    for name, start, end, minimum, first in [
        ("between.mp4", 1.2, 5.72, 50, False),
        ("exact-idr.mp4", 2, 4, 50, True),
        ("exact-idr-prefix.mp4", 2, 3.2, 25, True),
        ("one-before.mp4", 1.96, 4, 50, False),
        ("one-picture.mp4", 1.16, 1.2, 0, False),
        ("end-of-file.mp4", 7.36, 8, 0, False),
    ]:
        verify_case(runner, workspace, closed, name, seconds(start), seconds(end),
                    copied_min=minimum, first_copied=first)

    opened = workspace / "open.mp4"
    generate(opened, gop=31, open_gop=True)
    verify_case(runner, workspace, opened, "open-cut.mp4", seconds(.68), seconds(5.04),
                copied_min=62)
    variable = workspace / "variable.mp4"
    generate(variable, gop=27, vfr=True)
    times = frame_timing(variable)
    assert len({b[0] - a[0] for a, b in zip(times, times[1:])}) > 1
    verify_case(runner, workspace, variable, "vfr-cut.mp4", seconds(2.43), seconds(7.35), copied_min=27)

    lossless = workspace / "lossless.mp4"
    generate(lossless, gop=23, lossless=True)
    verify_case(runner, workspace, lossless, "lossless-cut.mp4", seconds(.44), seconds(3.8),
                lossless=True, copied_min=46)

    auxiliary = workspace / "audio and subtitles.mkv"
    generate(auxiliary, gop=48, auxiliary=True)
    for extension in ["mp4", "mkv"]:
        dst = verify_case(runner, workspace, auxiliary, f"auxiliary.{extension}", seconds(1.2),
                          seconds(4.12), copied_min=48,
                          tracks=[{"index": 0}, {"index": 1, "enabled": False}])
        check_auxiliary(auxiliary, dst, seconds(1.2), seconds(4.12))
    check_picture_subtitles(runner, workspace, closed)
    check_overlapping_subtitles(runner, workspace, closed)
    check_bounded_subtitle_probe(runner, workspace, closed)
    check_multichannel_aac(runner, workspace, closed)
    check_delayed_mix(runner, workspace, closed)

    # MPEG-4 Part 2 cannot be cut exactly: Original cuts it at keyframes as
    # before, or re-encodes it when asked to, and says which it did.
    copied, keyframe = export(runner, workspace, workspace / "mixed.mkv", "keyframe.mkv", 1.05, 3)
    assert keyframe["ok"] and "keyframe" in keyframe["note"], keyframe
    assert probe(copied, "-select_streams", "v", "-show_streams")["streams"][0]["codec_name"] == "mpeg4"
    encoded, reencoded = export(runner, workspace, workspace / "mixed.mkv", "reencoded.mkv", 1.05, 3,
                                reencode_inexact=True)
    assert reencoded["ok"] and "re-encoded" in reencoded["note"], reencoded
    assert probe(encoded, "-select_streams", "v", "-show_streams")["streams"][0]["codec_name"] != "mpeg4"
    # The fallbacks keep the subtitle tracks, cut to the clip: a cue begun
    # before the start keeps its tail, the last one does not lengthen the
    # file. As they are in MKV, as mov_text in MP4.
    with_cues = workspace / "mpeg4 with subtitles.mkv"
    cues = workspace / "fallback.srt"
    cues.write_text("1\n00:00:00,500 --> 00:00:02,500\nBegun before\n\n"
                    "2\n00:00:02,600 --> 00:00:03,800\nRuns past the end\n", encoding="utf-8")
    ffmpeg("-f", "lavfi", "-i", "testsrc2=size=160x96:rate=25:d=5", "-i", str(cues),
           "-map", "0:v", "-map", "1:s", "-c:v", "mpeg4", "-g", "25", "-c:s", "srt", "-y", str(with_cues))
    for name, options, wanted in [("keyframe-subs.mkv", {}, "subrip"),
                                  ("keyframe-subs.mp4", {}, "mov_text"),
                                  ("reencoded-subs.mp4", {"reencode_inexact": True}, "mov_text")]:
        output, reply = export(runner, workspace, with_cues, name, 1.05, 3, **options)
        assert reply["ok"] and reply["note"], reply
        streams = probe(output, "-select_streams", "s", "-show_streams")["streams"]
        assert [s["codec_name"] for s in streams] == [wanted], (name, streams)
        # The keyframe cut starts up to 0.05 s early, and everything with it
        early = 0.05 if "keyframe" in name else 0.
        text = command("ffmpeg", "-v", "error", "-i", str(output), "-map", "0:s:0", "-f", "srt", "-").decode()
        got = re.findall(r"(\d\d):(\d\d):(\d\d),(\d{3}) --> (\d\d):(\d\d):(\d\d),(\d{3})\s*\n([^\n]+)", text)
        spans = [(int(h) * 3600 + int(m) * 60 + int(x) + int(ms) / 1000,
                  int(h2) * 3600 + int(m2) * 60 + int(x2) + int(ms2) / 1000, line.strip())
                 for h, m, x, ms, h2, m2, x2, ms2, line in got]
        expected = [(0 + early, 1.45 + early, "Begun before"), (1.55 + early, 1.95 + early, "Runs past the end")]
        assert len(spans) == 2 and all(a[2] == b[2] and abs(a[0] - b[0]) < 0.06 and abs(a[1] - b[1]) < 0.06
                                       for a, b in zip(spans, expected)), (name, spans)
        length = float(probe(output, "-show_format")["format"]["duration"])
        assert length < 1.95 + early + 0.1, (name, length)
    # A track with nothing said in the range is left out, not the clip;
    # the one kept still has its language, title and forced flag
    two_tracks = workspace / "two subtitle tracks.mkv"
    early_only = workspace / "early.srt"
    early_only.write_text("1\n00:00:00,100 --> 00:00:00,600\nOnly at the start\n", encoding="utf-8")
    ffmpeg("-f", "lavfi", "-i", "testsrc2=size=160x96:rate=25:d=5", "-i", str(early_only), "-i", str(cues),
           "-map", "0:v", "-map", "1:s", "-map", "2:s", "-c:v", "mpeg4", "-g", "25", "-c:s", "srt",
           "-metadata:s:s:0", "language=eng", "-metadata:s:s:1", "language=jpn",
           "-metadata:s:s:1", "title=Signs", "-disposition:s:1", "forced", "-y", str(two_tracks))
    for name in ("one-track.mkv", "one-track.mp4"):
        output, reply = export(runner, workspace, two_tracks, name, 1.05, 3)
        assert reply["ok"], (name, reply)
        streams = probe(output, "-select_streams", "s", "-show_streams")["streams"]
        assert len(streams) == 1, (name, streams)
        tags = {k.lower(): v for k, v in streams[0].get("tags", {}).items()}
        assert tags.get("language") == "jpn", (name, streams[0])
        assert streams[0]["disposition"]["forced"] == 1, (name, streams[0])
        name_tag = "title" if name.endswith(".mkv") else "handler_name"
        assert tags.get(name_tag) == "Signs", (name, streams[0])
    # an MP4 source names its tracks by handler name only: kept from there too
    output, reply = export(runner, workspace, workspace / "one-track.mp4", "from-mp4.mkv", 0.1, 1.9)
    assert reply["ok"], reply
    streams = probe(output, "-select_streams", "s", "-show_streams")["streams"]
    assert len(streams) == 1, streams
    tags = {k.lower(): v for k, v in streams[0].get("tags", {}).items()}
    assert tags.get("title") == "Signs", streams[0]
    check_styled_fallback(runner, workspace)
    check_probe_cancellation(runner, workspace, with_cues)
    _, exact = export(runner, workspace, closed, "exact-note.mp4", seconds(1.2), seconds(2.4))
    assert exact["ok"] and exact["note"] == "", exact
    _, fallback = export(runner, workspace, workspace / "mixed.mkv", "fallback.mkv", 0, 2,
                         preset="quality")
    assert fallback["ok"], fallback

    slow = workspace / "cancel-source.mp4"
    generate(slow, gop=250, size="960x540", length=8)
    _, cancelled = export(runner, workspace, slow, "cancelled.mp4", seconds(.3), 7, cancel=True)
    assert not cancelled["ok"] and cancelled["cancelledWhileWorking"] and cancelled["heartbeats"] > 3, cancelled
    assert cancelled["error"] == "Cancelled.", cancelled
    print("Keyframe and re-encode fallbacks with their note and subtitles (an empty track left out, tags kept), full re-encode and mid-work cancellation: passed")


if __name__ == "__main__":
    runner, workspace = map(Path, sys.argv[1:3])
    if sys.argv[3:] == ["--picture-subtitles-only"]:
        closed = workspace / "closed.mp4"
        generate(closed, gop=50)
        check_picture_subtitles(runner, workspace, closed)
    elif sys.argv[3:] == ["--bounded-subtitle-probe-only"]:
        closed = workspace / "closed.mp4"
        generate(closed, gop=50)
        check_bounded_subtitle_probe(runner, workspace, closed)
    elif sys.argv[3:] == ["--aac-only"]:
        closed = workspace / "closed.mp4"
        generate(closed, gop=50)
        check_multichannel_aac(runner, workspace, closed)
    elif sys.argv[3:] == ["--overlap-only"]:
        closed = workspace / "closed.mp4"
        generate(closed, gop=50)
        check_overlapping_subtitles(runner, workspace, closed)
    elif sys.argv[3:] == ["--one-picture-only"]:
        check_one_picture_quality(runner, workspace)
    else:
        check_retry_policy(runner, workspace)
        if sys.argv[3:] != ["--retry-only"]:
            check_one_picture_quality(runner, workspace)
            main(runner, workspace)
