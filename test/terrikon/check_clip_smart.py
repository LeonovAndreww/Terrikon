#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the production smart clip planner and muxer on synthetic H.264."""

import array
import json
from pathlib import Path
import re
import subprocess
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[2]
WIDTH, HEIGHT, FPS, FRAMES = 160, 96, 30, 241


def run(*args):
    result = subprocess.run(args, capture_output=True, timeout=90)
    if result.returncode:
        raise RuntimeError(f"{args!r}: {result.stderr.decode(errors='replace').strip()}")
    return result.stdout


def metadata(file, what, fields, selector="v:0"):
    return json.loads(run("ffprobe", "-v", "error", "-select_streams", selector,
                          f"-show_{what}", "-show_entries", fields, "-of", "json", str(file)))


def frames(file):
    return metadata(file, "frames", "frame=best_effort_timestamp_time,key_frame")["frames"]


def payload(n):
    result = bytearray()
    for y in range(HEIGHT):
        for x in range(WIDTH):
            if 16 < y < 55 and 15 <= x < 143:
                bit = (x - 15) // 16
                v = 230 if n & (1 << bit) else 24
                result.extend((v, v, v))
            else:
                result.extend(((3 * n + y) % 180, (3 * x + n) % 180, (2 * y + n) % 180))
    return result


def source(temp, name, gop, open_gop=False, vfr=False, subtitles=False):
    raw = temp / "source.rgb"
    if not raw.exists():
        raw.write_bytes(b"".join(payload(n) for n in range(FRAMES)))
    output = temp / f"{name}.mp4"
    options = ["ffmpeg", "-v", "error", "-nostdin", "-f", "rawvideo", "-pixel_format", "rgb24",
               "-video_size", f"{WIDTH}x{HEIGHT}", "-framerate", str(FPS), "-i", str(raw),
               "-f", "lavfi", "-i",
               r"aevalsrc=0.3*sin(2*PI*437*t)*(between(t\,1.35\,1.47)+"
               r"between(t\,2.75\,2.90)+between(t\,6.35\,6.47)):s=48000:d=8.033333"]
    if subtitles:
        # One cue spans the beginning of the selection, one falls inside it.
        srt = temp / "source.srt"
        srt.write_text("1\n00:00:00,800 --> 00:00:02,000\nAlready speaking\n\n"
                       "2\n00:00:02,600 --> 00:00:03,400\nSecond cue\n")
        options.extend(["-i", str(srt)])
    options.extend(["-map", "0:v:0", "-map", "1:a:0"])
    if subtitles:
        options.extend(["-map", "2:s:0", "-c:s", "mov_text"])
    options += ["-c:v", "libx264", "-preset", "fast", "-profile:v", "high", "-pix_fmt", "yuv420p",
                "-g", str(gop), "-bf", "2", "-x264-params", f"scenecut=0:open-gop={int(open_gop)}",
                "-c:a", "aac"]
    if vfr:
        options += ["-vf", "select='not(mod(n,3))+not(mod(n,7))'", "-fps_mode", "vfr",
                    "-force_key_frames", "0,2,4,6"]
    run(*options, str(output))
    return output


def picture_ids(file):
    data = run("ffmpeg", "-v", "error", "-threads", "1", "-i", str(file), "-map", "0:v:0",
               "-fps_mode", "passthrough", "-pix_fmt", "rgb24", "-f", "rawvideo", "-")
    size = WIDTH * HEIGHT * 3
    assert len(data) % size == 0
    masks = []
    for frame in range(len(data) // size):
        i = frame * size
        code = 0
        for bit in range(8):
            pixel = i + (34 * WIDTH + 23 + bit * 16) * 3
            if data[pixel] > 128:
                code |= 1 << bit
        masks.append(code)
    return masks


def hashes(file):
    output = run("ffmpeg", "-v", "error", "-i", str(file), "-map", "0:v:0",
                 "-fps_mode", "passthrough", "-f", "framemd5", "-").decode()
    return [line.rsplit(",", 1)[1].strip() for line in output.splitlines()
            if line and not line.startswith("#")]


def audio_pulses(file):
    pcm = array.array("h")
    pcm.frombytes(run("ffmpeg", "-v", "error", "-i", str(file), "-map", "0:a:0",
                      "-ar", "48000", "-ac", "1", "-f", "s16le", "-"))
    previous = False
    result = []
    for pos in range(0, len(pcm), 480):
        active = max(abs(x) for x in pcm[pos:pos + 480]) > 1800
        if active and not previous:
            result.append(pos / 48000)
        previous = active
    return result


def verify(driver, directory, name, recording, start, end, minimum_copied=0):
    stage = directory / name
    stage.mkdir()
    output = stage / "clip.mp4"
    result = run(str(driver), str(recording), str(output), str(stage), str(start), str(end)).decode()
    count, copied = map(int, re.search(r"frames=(\d+) copied=(\d+)", result).groups())
    probe = frames(recording)
    wanted = [i for i, frame in enumerate(probe)
              if round(start * 1_000_000) <= round(float(frame["best_effort_timestamp_time"]) * 1_000_000)
              < round(end * 1_000_000)]
    assert copied >= minimum_copied, (name, copied)
    assert len(wanted) == count, (name, len(wanted), count)
    real_ids = picture_ids(recording)
    target = [real_ids[i] for i in wanted]
    measured = picture_ids(output)
    assert measured == target, (name, measured, target)
    input_hashes = hashes(recording)
    output_hashes = hashes(output)
    assert len(output_hashes) == count
    identical = sum(input_hashes[i] == actual for i, actual in zip(wanted, output_hashes))
    assert identical >= copied, (name, copied, identical)
    got_pts = [float(f["best_effort_timestamp_time"]) for f in frames(output)]
    start_pts = float(probe[wanted[0]]["best_effort_timestamp_time"])
    for i, actual in zip(wanted, got_pts):
        assert abs(actual - float(probe[i]["best_effort_timestamp_time"]) + start_pts) < .001, (name, i, actual)
    streams = metadata(output, "streams", "stream=codec_tag_string,start_time,duration")["streams"]
    assert streams[0]["codec_tag_string"] == "avc3"
    timeline = frames(recording)
    requested_end = wanted[-1] + 1
    if requested_end < len(timeline):
        duration = float(timeline[requested_end]["best_effort_timestamp_time"]) - start_pts
        assert abs(float(streams[0]["duration"]) - duration) <= .035, (name, streams[0], duration)
    run("ffmpeg", "-v", "error", "-xerror", "-i", str(output), "-f", "null", "-")
    print(f"{name}: {count} exact frame identities, {copied} copied, {identical} identical full hashes")
    return output


def main():
    with TemporaryDirectory(prefix="terrikon-smart-test-") as path:
        temp = Path(path)
        cflags = subprocess.check_output(["pkg-config", "--cflags", "Qt6Core"], text=True).split()
        libs = subprocess.check_output(["pkg-config", "--libs", "Qt6Core"], text=True).split()
        driver = temp / "driver"
        run("c++", "-std=c++17", "-fPIC", "-Wall", "-Wextra", "-Werror", *cflags,
            str(ROOT / "modules/gui/qt/terrikon/clip_smart.cpp"),
            str(ROOT / "test/terrikon/clip_smart_driver.cpp"), *libs, "-o", str(driver))
        normal = source(temp, "closed", 60)
        with_audio = verify(driver, temp, "inside-both", normal, 1.2, 7.5, 120)
        selected_audio = audio_pulses(with_audio)
        expected_audio = [t - 1.2 for t in audio_pulses(normal)]
        assert len(selected_audio) == len(expected_audio) == 3, selected_audio
        assert max(abs(a - b) for a, b in zip(selected_audio, expected_audio)) <= .02
        print("audio pulse positions:", selected_audio)
        verify(driver, temp, "start-on-idr", normal, 2, 6, 120)
        verify(driver, temp, "one-before-idr", normal, 1.966667, 6, 120)
        verify(driver, temp, "shorter-than-gop", normal, .30, .77)
        other = source(temp, "closed-45", 45)
        verify(driver, temp, "gop-45", other, .4, 7.22, 135)
        opening = source(temp, "open", 60, open_gop=True)
        verify(driver, temp, "open-gop", opening, 1.2, 7.5)
        variable = source(temp, "variable", 90, vfr=True)
        verify(driver, temp, "variable-frame-rate", variable, 1.2, 7.5, 30)
        subtitled = source(temp, "subtitled", 60, subtitles=True)
        result = verify(driver, temp, "subtitles", subtitled, 1.2, 7.5, 120)
        subs = run("ffmpeg", "-v", "error", "-i", str(result), "-map", "0:s:0", "-f", "srt", "-").decode()
        print(subs.strip())
        assert "00:00:00,000 --> 00:00:00,800\nAlready speaking" in subs, subs
        assert "00:00:01,400 --> 00:00:02,200\nSecond cue" in subs, subs
        trimmed = verify(driver, temp, "subtitle-end", subtitled, 1.2, 3.0)
        subs = run("ffmpeg", "-v", "error", "-i", str(trimmed), "-map", "0:s:0", "-f", "srt", "-").decode()
        assert "00:00:01,400 --> 00:00:01,800\nSecond cue" in subs, subs


if __name__ == "__main__":
    main()
