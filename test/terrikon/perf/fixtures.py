"""Generate and verify the benchmark's synthetic FFmpeg corpus."""

import fcntl
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile


RECIPE = 1
LIBRARY_SIZE = 300
HD = "1080p-h264.mp4"
UHD = "4k-hevc.mp4"
MUSIC = "music.flac"
LIBRARY = "library"
NAMES = [HD, UHD, MUSIC] + [
    f"{LIBRARY}/track-{index:03d}.flac" for index in range(1, LIBRARY_SIZE + 1)
]


def run_ffmpeg(*args):
    subprocess.run(
        ["ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "error",
         "-filter_threads", "2", *map(str, args)],
        check=True,
    )


def video(path, size, frames, codec, options):
    # One IDR every two seconds gives the seeks work between keyframes.
    run_ffmpeg(
        "-f", "lavfi", "-i", f"testsrc2=size={size}:rate=24",
        "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000",
        "-map", "0:v", "-map", "1:a", "-frames:v", frames, "-shortest",
        "-c:v", codec, "-pix_fmt", "yuv420p", "-preset", "ultrafast",
        "-threads:v", "2", "-g", "48", *options,
        "-c:a", "aac", "-b:a", "96k", "-flags:a", "+bitexact",
        "-fflags", "+bitexact", "-movflags", "+faststart", path,
    )


def generate(destination, scratch):
    print("Generating 1080p H.264 (240 s)…", flush=True)
    video(destination / HD, "1920x1080", 24 * 240, "libx264",
          ["-crf", "23", "-x264-params", "scenecut=0"])
    print("Generating 4K HEVC (48 s)…", flush=True)
    video(destination / UHD, "3840x2160", 24 * 48, "libx265",
          ["-crf", "26", "-x265-params",
           "pools=none:frame-threads=2:wpp=0:scenecut=0:log-level=error"])
    print(f"Generating music with cover art and {LIBRARY_SIZE} library tracks…", flush=True)
    cover = scratch / "cover.png"
    run_ffmpeg("-f", "lavfi", "-i", "testsrc2=size=512x512",
               "-frames:v", "1", "-threads:v", "1", "-update", "1", cover)
    run_ffmpeg(
        "-f", "lavfi", "-i",
        "aevalsrc=(sin(2*PI*110*t)*(0.55+0.35*sin(2*PI*2*t))"
        "+sin(2*PI*440*t)*0.07)*0.75:s=48000:d=90",
        "-i", cover, "-map", "0:a", "-map", "1:v", "-c:a", "flac",
        "-sample_fmt", "s16", "-c:v", "copy", "-disposition:v", "attached_pic",
        "-metadata", "title=Perf visualizer", "-fflags", "+bitexact", destination / MUSIC,
    )
    source = scratch / "library-source.flac"
    run_ffmpeg("-f", "lavfi", "-i", "sine=frequency=330:sample_rate=44100:duration=10",
               "-c:a", "flac", "-fflags", "+bitexact", source)
    (destination / LIBRARY).mkdir()
    for index, name in enumerate(NAMES[3:], 1):
        run_ffmpeg("-i", source, "-c", "copy", "-fflags", "+bitexact",
                   "-metadata", f"title=Track {index:03d}",
                   "-metadata", f"album=Album {(index - 1) // 10 + 1:02d}",
                   "-metadata", f"artist=Artist {(index - 1) // 50 + 1:02d}",
                   "-metadata", f"track={(index - 1) % 10 + 1}", destination / name)


def digest(path):
    sha256 = hashlib.sha256()
    with path.open("rb") as media:
        for block in iter(lambda: media.read(1024 * 1024), b""):
            sha256.update(block)
    return sha256.hexdigest()


def inventory(destination):
    paths = {path.relative_to(destination).as_posix()
             for path in destination.rglob("*") if not path.is_dir()}
    if paths - {"manifest.json"} != set(NAMES):
        raise ValueError(f"Unexpected file list in fixture corpus {destination}")
    return {name: digest(destination / name) for name in NAMES}


def prepare(cache):
    ffmpeg = subprocess.check_output(["ffmpeg", "-version"], text=True)
    key = hashlib.sha256(ffmpeg.encode()).hexdigest()[:16]
    cache.mkdir(parents=True, exist_ok=True)
    destination = cache / f"recipe-{RECIPE}-{key}"
    with (cache / ".lock").open("ab") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        if destination.exists():
            manifest = json.loads((destination / "manifest.json").read_text())
            if (manifest["recipe"] != RECIPE or manifest["ffmpeg"] != ffmpeg
                    or manifest["sha256"] != inventory(destination)):
                raise ValueError(f"Fixture verification failed for {destination}")
        else:
            # Publish the corpus atomically so there is no reusable partial encode.
            with tempfile.TemporaryDirectory(prefix=".encode-", dir=cache) as tmp:
                scratch = Path(tmp)
                candidate = scratch / destination.name
                candidate.mkdir()
                generate(candidate, scratch)
                manifest = {"recipe": RECIPE, "ffmpeg": ffmpeg,
                            "sha256": inventory(candidate)}
                (candidate / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
                os.rename(candidate, destination)
    return destination, manifest
