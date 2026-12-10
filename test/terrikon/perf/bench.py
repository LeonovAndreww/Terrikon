#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Measure a Linux Terrikon build without touching the normal user profile."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import secrets
import shutil
import socket
import sqlite3
import statistics
import subprocess
import sys
import tempfile
import threading
import time
from contextlib import contextmanager

SCENARIOS = ("startup", "idle", "1080p", "4k", "seek", "music", "library", "styles")
SEEK_POINTS = (.12, .72, .30, .83, .23, .66, .38, .76)
REVISION = 1
FIXTURE_REVISION = 2
CLOCK = os.sysconf("SC_CLK_TCK")


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def tagged_mp3(stream, number):
    """Small unique track metadata; reuse audio bytes without hardlinks."""
    def frame(name, value):
        data = b"\0" + value.encode("ascii")
        return name.encode("ascii") + len(data).to_bytes(4, "big") + b"\0\0" + data
    tag = b"".join((frame("TIT2", f"Track {number:04d}"), frame("TPE1", "Terrikon fixture"),
                    frame("TALB", f"Album {number // 20:02d}"),
                    frame("TRCK", str(number % 20 + 1))))
    encoded_length = bytes((len(tag) >> bits) & 127 for bits in (21, 14, 7, 0))
    return b"ID3\x03\x00\x00" + encoded_length + tag + stream


def fixtures(directory, ffmpeg, quick=False):
    """Generate media once and record exactly which files every run used."""
    manifest = directory / "manifest.json"
    signature = {"fixture_version": FIXTURE_REVISION, "quick": quick}
    if directory.exists():
        data = json.loads(manifest.read_text())
        if any(data.get(k) != v for k, v in signature.items()):
            raise ValueError("Fixture directory belongs to a different fixture profile")
        if any(digest(directory / n) != sha for n, sha in data["files"].items()):
            raise ValueError("Fixture contents no longer match their manifest")
        return data
    directory.parent.mkdir(parents=True, exist_ok=True)
    ffmpeg_version = subprocess.check_output([ffmpeg, "-version"], text=True).splitlines()[0]
    with tempfile.TemporaryDirectory(prefix=".terrikon-media-", dir=directory.parent) as tmp:
        stage = Path(tmp)
        common = [ffmpeg, "-nostdin", "-hide_banner", "-loglevel", "error",
                  "-fflags", "+bitexact", "-filter_threads", "1"]
        def encode(name, *args):
            subprocess.run([*common, *args, str(stage / name)], check=True, timeout=360)
        sec = 9 if quick else 100
        encode("1080.mp4", "-f", "lavfi", "-i", f"testsrc2=s=1920x1080:r=30:d={sec}",
               "-an", "-c:v", "libx264", "-preset", "ultrafast", "-threads", "2",
               "-g", "60", "-crf", "25", "-pix_fmt", "yuv420p",
               "-flags:v", "+bitexact", "-map_metadata", "-1")
        sec4k = 6 if quick else 35
        encode("2160.mp4", "-f", "lavfi", "-i", f"testsrc2=s=3840x2160:r=30:d={sec4k}",
               "-an", "-c:v", "libx265", "-preset", "ultrafast", "-threads", "2",
               "-x265-params", "pools=none:frame-threads=2:log-level=error:keyint=60",
               "-crf", "28", "-pix_fmt", "yuv420p", "-flags:v", "+bitexact",
               "-map_metadata", "-1")
        encode("cover.png", "-f", "lavfi", "-i", "smptebars=s=600x600",
               "-frames:v", "1", "-threads", "1")
        encode("music.mp3", "-f", "lavfi", "-i", f"sine=f=330:r=48000:d={sec}",
               "-i", str(stage / "cover.png"), "-map", "0:a", "-map", "1:v",
               "-c:a", "libmp3lame", "-b:a", "128k", "-c:v", "copy",
               "-disposition:v", "attached_pic", "-id3v2_version", "3",
               "-metadata", "title=Terrikon fixture", "-metadata", "artist=Bench")
        encode("track.mp3", "-f", "lavfi", "-i", "sine=f=440:r=44100:d=2",
               "-c:a", "libmp3lame", "-b:a", "96k", "-id3v2_version", "0", "-map_metadata", "-1")
        folder = stage / "library"
        folder.mkdir()
        stream = (stage / "track.mp3").read_bytes()
        for n in range(12 if quick else 400):
            album = folder / f"album-{n // 20:02d}"
            album.mkdir(exist_ok=True)
            (album / f"track-{n:04d}.mp3").write_bytes(tagged_mp3(stream, n))
        (stage / "track.mp3").unlink()
        data = {**signature, "ffmpeg": ffmpeg_version,
                "files": {str(p.relative_to(stage)): digest(p)
                          for p in sorted(stage.rglob("*")) if p.is_file()}}
        (stage / "manifest.json").write_text(json.dumps(data, indent=2) + "\n")
        shutil.copytree(stage, directory)
    return data


def proc_sample(pid):
    files = Path(f"/proc/{pid}")
    tail = (files / "stat").read_text().rpartition(") ")[2].split()
    cpu = (int(tail[11]) + int(tail[12])) / CLOCK
    rss = int(tail[21]) * os.sysconf("SC_PAGE_SIZE") // 1024
    pss = None
    try:
        for line in (files / "smaps_rollup").read_text().splitlines():
            if line.startswith("Pss:"):
                pss = int(line.split()[1])
                break
    except OSError:
        pass
    return {"rss_kib": rss, "pss_kib": pss, "cpu_seconds": cpu}


class Sampler:
    def __init__(self, pid, interval):
        self.pid, self.interval = pid, interval
        self.samples = []
        self.done = threading.Event()
        self.poller = threading.Thread(target=self.poll, daemon=True)

    def poll(self):
        while not self.done.is_set():
            stamp = time.monotonic()
            try:
                self.samples.append({"t": stamp, **proc_sample(self.pid)})
            except (FileNotFoundError, ProcessLookupError):
                return
            if self.done.wait(max(0, self.interval - (time.monotonic() - stamp))):
                return

    def __enter__(self):
        self.poller.start()
        return self

    def __exit__(self, *_):
        self.done.set()
        self.poller.join()


def metrics(samples, start, end):
    rows = [s for s in samples if start <= s["t"] <= end]
    tail = [s for s in rows if s["t"] >= end - .25 * (end - start)]
    result = {"samples": len(rows), "tail_samples": len(tail)}
    for key in ("rss_kib", "pss_kib"):
        raw = [s[key] for s in rows if s[key] is not None]
        stable = [s[key] for s in tail if s[key] is not None]
        result["peak_" + key] = max(raw) if raw else None
        result["steady_" + key] = statistics.median(stable) if stable else None
    result["cpu_pct"] = None
    if len(rows) > 1 and rows[-1]["t"] > rows[0]["t"]:
        result["cpu_pct"] = 100 * (rows[-1]["cpu_seconds"] - rows[0]["cpu_seconds"]) / (
            rows[-1]["t"] - rows[0]["t"])
    return result


class Automation:
    def __init__(self, port, token, process):
        self.port, self.token, self.process = port, token, process
        self.request_ms = []

    def send(self, command, timeout=3):
        if "\r" in command or "\n" in command:
            raise ValueError("Automation command must occupy one line")
        if self.process.poll() is not None:
            raise RuntimeError(f"Terrikon exited with status {self.process.returncode}")
        started = time.monotonic()
        with socket.create_connection(("127.0.0.1", self.port), timeout) as s, s.makefile("rb") as incoming:
            s.sendall(f"auth {self.token}\n".encode("ascii"))
            response = json.loads(incoming.readline(4096))
            if not response.get("ok"):
                raise RuntimeError("Automation authentication failed")
            s.sendall(command.encode("utf-8") + b"\n")
            reply = json.loads(incoming.readline(1 << 20))
        self.request_ms.append(1000 * (time.monotonic() - started))
        if reply.get("ok") is False or isinstance(reply.get("error"), str):
            raise RuntimeError(reply.get("error", f"Automation failed: {command}"))
        return reply

    def js(self, expression):
        return self.send("eval " + expression).get("value")

    def wait(self, check, *, timeout, label):
        expires = time.monotonic() + timeout
        last = None
        while time.monotonic() < expires:
            try:
                value = check()
                if value:
                    return value
            except (OSError, ValueError, RuntimeError) as error:
                if self.process.poll() is not None:
                    raise RuntimeError(f"Terrikon exited during {label}") from error
                last = error
            time.sleep(.08)
        raise TimeoutError(f"{label}: timed out ({last or 'predicate not satisfied'})")


@contextmanager
def player(args, directory, log, media, ml=False):
    with socket.socket() as port:
        port.bind(("127.0.0.1", 0))
        planned_port = port.getsockname()[1]
    token = secrets.token_hex(24)
    env = {**os.environ, "LC_ALL": "C.UTF-8", "TZ": "UTC", "LIBGL_ALWAYS_SOFTWARE": "1",
           "QT_QPA_PLATFORM": "xcb", "QT_NO_MITSHM": "1", "QT_XCB_NO_XI2": "1",
           "TERRIKON_AUTOMATION": str(planned_port), "TERRIKON_AUTOMATION_TOKEN": token}
    if args.backend == "software":
        env["QT_QUICK_BACKEND"] = "software"
    else:
        env.pop("QT_QUICK_BACKEND", None)
    for key, leaf in (("HOME", "home"), ("XDG_DATA_HOME", "data"), ("XDG_CONFIG_HOME", "config"),
                      ("XDG_CACHE_HOME", "cache"), ("XDG_RUNTIME_DIR", "runtime")):
        path = directory / leaf
        path.mkdir(mode=0o700)
        env[key] = str(path)
    if args.build:
        b = args.build
        env["VLC_PLUGIN_PATH"] = str(b / "modules")
        env["VLC_LIB_PATH"] = str(b / "modules")
        env["VLC_LIBEXEC_PATH"] = str(b / "modules")
        env["LD_LIBRARY_PATH"] = ":".join([str(b / "src"), str(b / "lib"), env.get("LD_LIBRARY_PATH", "")]).rstrip(":")
    cmd = [str(args.program), "--intf=qt", "--no-qt-privacy-ask", "--no-qt-system-tray",
           "--no-auto-preparse", "--aout=adummy", "--no-video-title-show", "--no-osd",
           "--dec-dev=none", "--media-library" if ml else "--no-media-library"]
    if args.compositor != "auto":
        cmd.append("--qt-compositor=" + args.compositor)
    if args.vout:
        cmd.extend(["--no-embedded-video", "--vout=" + args.vout])
    if media:
        cmd.extend(["--playlist-autostart", str(media)])
    with log.open("wb") as stream:
        start = time.monotonic()
        proc = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=stream, stderr=subprocess.STDOUT, env=env)
        try:
            with Sampler(proc.pid, args.sample_interval) as sampler:
                yield Automation(planned_port, token, proc), sampler, start
        finally:
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()


def get_frame_counts(ui):
    out = json.loads(ui.js("JSON.stringify(Player.stats)") or "null")
    if not isinstance(out, dict) or not all(k in out for k in ("displayed", "lost", "late", "decodedVideo")):
        raise RuntimeError("Player did not expose frame counters")
    return {k: int(out[k]) for k in ("displayed", "lost", "late", "decodedVideo")}


def play_ready(ui, audio, timeout):
    def playing():
        status = ui.send("player")
        if status.get("error"):
            raise RuntimeError("VLC playback reported an input error")
        return status["state"] == "playing" and status["time"] > 0 and (
            status["audioTracks"] > 0 if audio else status["videoTracks"] > 0)
    ui.wait(playing, timeout=timeout, label="playback")


def hold_window(ui, seconds, health=None):
    deadline = time.monotonic() + seconds
    while True:
        if ui.process.poll() is not None:
            raise RuntimeError(f"Terrikon exited with status {ui.process.returncode}")
        if health:
            health()
        left = deadline - time.monotonic()
        if left <= 0:
            return
        time.sleep(min(1., left))


def library_count(data):
    for db in data.glob("*/ml/ml.db"):
        try:
            with sqlite3.connect(db.as_uri() + "?mode=ro", uri=True, timeout=.1) as connection:
                return connection.execute("SELECT COUNT(*) FROM Media").fetchone()[0]
        except sqlite3.OperationalError:
            pass  # Not initialized, being migrated, or briefly locked.
    return 0


def execute(args, scenario, profile, logs, media_dir):
    with tempfile.TemporaryDirectory(prefix=f"{scenario}-", dir=profile) as path:
        path = Path(path)
        result = execute_profile(args, scenario, path, logs, media_dir)
        if scenario == "library":
            # A second SQLite connection can block the live discoverer even
            # in read-only mode. Validate the count only after shutdown.
            count = library_count(path / "data")
            expected = 12 if args.quick else 400
            if count != expected:
                raise RuntimeError(f"Library finished with {count} indexed entries; expected {expected}")
            result["library_entries"] = count
        return result


def execute_profile(args, scenario, path, logs, media_dir):
    clip = {"1080p": "1080.mp4", "4k": "2160.mp4", "seek": "1080.mp4", "music": "music.mp3",
            "styles": "music.mp3"}.get(scenario)
    media = media_dir / clip if clip else None
    with player(args, path, logs / f"{scenario}.log", media,
                ml=scenario == "library") as (ui, sampler, started):
        ui.wait(lambda: ui.js("MainCtx.intfMainWindow.visible && MainCtx.intfMainWindow.width > 100"),
                timeout=args.timeout, label="visible window and responsive UI")
        ready = time.monotonic()
        result = {"startup_ms": (ready - started) * 1000}
        if scenario == "startup":
            # Include the first real sample after the startup barrier.
            hold_window(ui, .5 if args.quick else 2.)
            end = time.monotonic()
            result.update(metrics(sampler.samples, started, end))
            return result
        window = 2. if args.quick else 20.
        if clip:
            play_ready(ui, scenario in ("music", "styles"), args.timeout)
        if scenario == "music":
            if ui.js("Visualizer.style = 1; Visualizer.style") != 1:
                raise RuntimeError("Cannot enable the music visualization")

        ui.request_ms.clear()
        frame_before = get_frame_counts(ui) if scenario in ("1080p", "4k", "seek") else None
        if scenario == "idle":
            begin = time.monotonic()
            hold_window(ui, 2. if args.quick else 60.)
        elif scenario == "seek":
            begin = time.monotonic()
            sought = []
            for fraction in SEEK_POINTS[:3] if args.quick else SEEK_POINTS:
                mark = time.monotonic()
                status = ui.send("player")
                ui.js(f"Player.position = {fraction}")
                ui.wait(lambda: abs(ui.send("player")["time"] - status["length"] * fraction) < 1.,
                        timeout=min(8, args.timeout), label=f"seek to {fraction:.0%}")
                sought.append((time.monotonic() - mark) * 1000)
                hold_window(ui, .3 if args.quick else 1.)
            result["seek_median_ms"] = statistics.median(sought)
        elif scenario == "library":
            uri = json.dumps((media_dir / "library").as_uri())
            if not ui.js("MainCtx.mediaLibraryAvailable"):
                raise RuntimeError("Build has no usable media library")
            ui.wait(lambda: ui.js("Boolean(dropFolders.item)"), timeout=args.timeout,
                    label="library source model")
            begin = time.monotonic()
            ui.js(f"dropFolders.item.add({uri})")
            def done():
                return ui.js("MainCtx.mediaLibrary.idle && !MainCtx.mediaLibrary.discoveryPending"
                             " && Boolean(MainCtx.mediaLibrary.discoveryEntryPoint)")
            ui.wait(done, timeout=args.timeout, label="library scan and parsing")
            result["library_scan_ms"] = (time.monotonic() - begin) * 1000
            open_at = time.monotonic()
            ui.js('History.push(["music", "tracks"])')
            ui.wait(lambda: any(item.get("id") == "tracklistdisplay_id"
                                for item in ui.send("items tracklistdisplay_id").get("items", [])),
                    timeout=args.timeout, label="music library track list")
            result["library_view_ms"] = (time.monotonic() - open_at) * 1000
            hold_window(ui, 2. if args.quick else 5.)
        elif scenario == "styles":
            ui.js("DialogsProvider.prefsDialog()")
            widgets = ui.send("widgets Classic").get("widgets", [])
            selections = [w for w in widgets if "QComboBox" in w["type"] and w["text"] == "Classic"]
            if len(selections) != 1:
                raise RuntimeError(f"Expected a unique material selector, found {len(selections)}")
            ref = selections[0]["ref"]
            begin = time.monotonic()
            cycle = ((1, "mono"), (2, "frosted"), (3, "fluid"), (4, "layered"), (0, "classic"))
            for _ in range(1 if args.quick else 3):
                for index, selected in cycle:
                    ui.send(f"set ref:{ref} currentIndex {index}")
                    if ui.js("MainCtx.playerSurfacePreset") != selected:
                        raise RuntimeError(f"Style preview did not select {selected}")
                    hold_window(ui, .2 if args.quick else .8)
        else:
            begin = time.monotonic()
            def active():
                state = ui.send("player")
                if state.get("error") or state["state"] != "playing":
                    raise RuntimeError(f"Playback not active: {state}")
            hold_window(ui, window, health=active)
        end = time.monotonic()
        result.update(metrics(sampler.samples, begin, end))
        if frame_before is not None:
            counter = get_frame_counts(ui)
            result["frames"] = {key: counter[key] - frame_before[key] for key in frame_before}
            if min(result["frames"].values()) < 0:
                result["frame_warning"] = "The player reset frame counters during this scenario"
            elif not result["frames"]["displayed"]:
                result["frame_warning"] = "No displayed frames; this is not a valid presentation metric"
        if ui.request_ms:
            result["ui_roundtrip_median_ms"] = statistics.median(ui.request_ms)
        result["measured_seconds"] = end - begin
        return result


METRICS = ("startup_ms", "peak_rss_kib", "steady_rss_kib", "peak_pss_kib",
           "steady_pss_kib", "cpu_pct", "seek_median_ms", "library_scan_ms", "library_view_ms",
           "ui_roundtrip_median_ms", "frames_lost", "frames_late")


def metric_rows(runs):
    for scenario in SCENARIOS:
        phase = [r[scenario] for r in runs if scenario in r and not r[scenario].get("failure")]
        if not phase:
            continue
        for key in METRICS:
            values = [row.get("frames", {}).get(key.removeprefix("frames_"))
                      if key.startswith("frames_") and not row.get("frame_warning")
                      else row.get(key) for row in phase]
            values = [n for n in values if isinstance(n, (int, float))]
            if values:
                median = statistics.median(values)
                spread = statistics.median(abs(v - median) for v in values)
                yield (scenario, key), {"median": median, "min": min(values),
                                        "max": max(values), "mad": spread, "n": len(values)}


def print_runs(summary):
    print(f"{'Scenario':<10} {'Metric':<24} {'Median':>10} {'Min':>10} {'Max':>10} {'n':>3}")
    for (name, key), row in metric_rows(summary["runs"]):
        print(f"{name:<10} {key:<24} {row['median']:>10.2f} {row['min']:>10.2f} "
              f"{row['max']:>10.2f} {row['n']:>3}")
    for n, trial in enumerate(summary["runs"], 1):
        for scenario, result in trial.items():
            if result.get("failure") or result.get("frame_warning"):
                print(f"Run {n}, {scenario}: {result.get('failure') or result['frame_warning']}")


def config(args, media):
    host = hashlib.sha256(socket.gethostname().encode()).hexdigest()[:12]
    return {"host": host, "system": os.uname().release,
            "affinity": sorted(os.sched_getaffinity(0)), "fixtures": media,
            "backend": args.backend, "rhi_backend": os.environ.get("QSG_RHI_BACKEND"),
            "compositor": args.compositor, "vout": args.vout,
            "sample_interval_s": args.sample_interval, "scenarios": args.scenarios,
            "quick": args.quick}


def publish(args):
    args.output = args.output.resolve()
    if args.output.exists():
        raise FileExistsError(f"Result already exists: {args.output}")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    logs = args.output.with_suffix(".logs")
    logs.mkdir()
    vars_ignored = ("VLC_USERDATA_PATH", "VLC_CONFIG_PATH", "VLC_CACHE_PATH")
    if any(os.environ.get(key) for key in vars_ignored):
        raise ValueError("Unset VLC profile overrides before running")
    media = fixtures(args.fixtures.resolve(), args.ffmpeg, args.quick)
    args.build = args.build.resolve() if args.build else None
    args.program = args.program.resolve() if args.program else args.build / "bin/terrikon"
    if not args.program.is_file():
        raise FileNotFoundError(f"Terrikon executable missing: {args.program}")
    manifest = {"revision": REVISION, "label": args.label, "program_sha256": digest(args.program),
                "environment": config(args, media), "runs": []}
    plugin = args.build / "modules/libqt_plugin.so" if args.build else None
    if plugin and plugin.is_file():
        manifest["qt_plugin_sha256"] = digest(plugin)
    with tempfile.TemporaryDirectory(prefix="terrikon-perf-") as profile:
        for run in range(1, args.repeats + 1):
            folder = logs / f"run-{run:02d}"
            folder.mkdir()
            results = {}
            for scenario in args.scenarios:
                print(f"Run {run}/{args.repeats}: {scenario}", flush=True)
                try:
                    results[scenario] = execute(args, scenario, Path(profile), folder, args.fixtures.resolve())
                except (RuntimeError, ValueError, OSError) as error:
                    results[scenario] = {"failure": str(error)}
            manifest["runs"].append(results)
    with args.output.open("x") as f:
        json.dump(manifest, f, indent=2, allow_nan=False)
        f.write("\n")
    print_runs(manifest)
    return int(any("failure" in v for run in manifest["runs"] for v in run.values()))


def compare(before, after, threshold):
    stable = ("host", "system", "affinity", "fixtures", "backend", "compositor", "vout",
              "sample_interval_s", "quick", "rhi_backend")
    differences = [k for k in stable if before["environment"][k] != after["environment"][k]]
    if before["revision"] != after["revision"]:
        differences.append("harness revision")
    if differences:
        raise ValueError("Non-comparable runs differ in: " + ", ".join(differences))
    first, second = dict(metric_rows(before["runs"])), dict(metric_rows(after["runs"]))
    print(f"{'Scenario':<10} {'Metric':<24} {'Before':>10} {'After':>10} {'Delta':>10}  Assessment")
    for location in sorted(first.keys() ^ second.keys()):
        print(f"{location[0]} {location[1]}: no matched value")
    for location, old in first.items():
        if location not in second:
            continue
        new = second[location]
        change = new["median"] - old["median"]
        floor = max(abs(old["median"]) * threshold / 100, 2 * old["mad"], 2 * new["mad"])
        overlap = min(old["max"], new["max"]) >= max(old["min"], new["min"])
        if min(old["n"], new["n"]) < 3:
            label = "fewer than three trials"
        elif abs(change) <= floor or overlap:
            label = "within threshold/spread"
        else:
            label = "above observed noise"
        print(f"{location[0]:<10} {location[1]:<24} {old['median']:>10.2f} "
              f"{new['median']:>10.2f} {change:>+10.2f}  {label}")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="mode", required=True)
    run = sub.add_parser("run", help="generate fixtures if needed and benchmark the build")
    target = run.add_mutually_exclusive_group(required=True)
    target.add_argument("--build", type=Path, help="Terrikon Meson build directory")
    target.add_argument("--program", type=Path, help="installed Terrikon program")
    run.add_argument("--output", type=Path, required=True, help="new JSON result path")
    run.add_argument("--fixtures", type=Path, required=True, help="new or verified fixture directory")
    run.add_argument("--ffmpeg", default="ffmpeg")
    run.add_argument("--label", default="unlabeled")
    run.add_argument("--repeats", type=int, default=3)
    run.add_argument("--timeout", type=float, default=90)
    run.add_argument("--sample-interval", type=float, default=.25)
    run.add_argument("--scenarios", nargs="+", choices=SCENARIOS, default=SCENARIOS)
    run.add_argument("--backend", choices=("software", "rhi"), default="software")
    run.add_argument("--compositor", choices=("auto", "dummy"), default="auto")
    run.add_argument("--vout", help="use an external video window with this VLC output module")
    run.add_argument("--quick", action="store_true", help="short, smaller library smoke test")
    run.add_argument("--under-display", action="store_true", help="use the already isolated DISPLAY")
    diff = sub.add_parser("compare", help="compare matched replicated runs")
    diff.add_argument("before", type=Path)
    diff.add_argument("after", type=Path)
    diff.add_argument("--noise-percent", type=float, default=5)
    args = parser.parse_args(argv)
    try:
        if args.mode == "compare":
            if not 0 <= args.noise_percent <= 100:
                parser.error("--noise-percent must be between 0 and 100")
            compare(json.loads(args.before.read_text()), json.loads(args.after.read_text()), args.noise_percent)
            return 0
        if not (1 <= args.repeats <= 30 and .05 <= args.sample_interval <= 1 and 0 < args.timeout <= 600):
            parser.error("require 1–30 repeats, sample interval 0.05–1s and timeout up to 600s")
        if len(set(args.scenarios)) != len(args.scenarios):
            parser.error("scenarios cannot be repeated within one trial")
        if not args.under_display:
            xvfb = shutil.which("xvfb-run")
            if not xvfb:
                parser.error("install xvfb-run or use --under-display with an isolated Xvfb")
            return subprocess.call([xvfb, "-a", "-s", "-screen 0 1440x900x24 -noreset", sys.executable,
                                    __file__, *(sys.argv[1:] if argv is None else argv), "--under-display"])
        if not os.environ.get("DISPLAY"):
            parser.error("--under-display requires DISPLAY")
        return publish(args)
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
        parser.exit(2, f"benchmark: {error}\n")


if __name__ == "__main__":
    sys.exit(main())
