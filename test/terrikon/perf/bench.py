#!/usr/bin/env python3
"""Run or compare the Terrikon performance benchmark on Linux."""

import argparse
from datetime import datetime, timezone
import os
from pathlib import Path
import platform
import shutil
import signal
import subprocess
import sys
import tempfile
import time

sys.dont_write_bytecode = True

import fixtures
import report
import sampling
import scenarios


SCHEMA = 1


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    default_cache = Path(os.environ.get("XDG_CACHE_HOME") or Path.home() / ".cache") / "terrikon-perf"

    prepare = commands.add_parser("prepare", help="generate or verify the fixture corpus")
    run = commands.add_parser("run", help="run isolated scenarios in Xvfb")
    for command in (prepare, run):
        command.add_argument("--media-dir", type=Path, default=default_cache,
                             help=f"fixture cache (default: {default_cache})")
    run.add_argument("--app", required=True, help="Terrikon executable or exec-style launcher")
    run.add_argument("--app-arg", action="append", default=[], help="extra player argument (repeatable)")
    run.add_argument("--label", help="build identifier shown in comparisons")
    run.add_argument("--output", type=Path, required=True, help="new directory for JSON and logs")
    run.add_argument("--repeat", type=int, default=3, help="repetitions per scenario (default: 3)")
    run.add_argument("--qt-backend", choices=("opengl", "software"), default="opengl")
    run.add_argument("--vout", default="xcb_x11", help="VLC video output (default: xcb_x11)")
    run.add_argument("--under-xvfb", action="store_true", help=argparse.SUPPRESS)
    compare = commands.add_parser("compare", help="compare two results.json files")
    compare.add_argument("before", type=Path)
    compare.add_argument("after", type=Path)
    compare.add_argument("--noise-percent", type=report.noise_percent, default=5)
    compare.add_argument("--all", action="store_true", help="include metrics within noise")
    compare.add_argument("--allow-mismatch", action="store_true", help="allow different benchmark conditions")
    for command in (run, compare):
        command.add_argument("--scenario", action="append", choices=scenarios.SCENARIOS,
                             help="limit to this scenario (repeatable)")
    args = parser.parse_args()
    if args.command == "run" and args.repeat < 1:
        parser.error("--repeat must be positive")
    return args


def require(*programs):
    missing = [program for program in programs if shutil.which(program) is None]
    if missing:
        raise ValueError("Missing required commands: " + ", ".join(missing))


def host_info():
    cpu = Path("/proc/cpuinfo").read_text().splitlines()
    cpu_model = next((line.partition(":")[2].strip() for line in cpu
                      if line.startswith("model name")), platform.processor())
    renderer = None
    if shutil.which("glxinfo"):
        try:
            glx = subprocess.run(
                ["glxinfo", "-B"], env=os.environ | {"LIBGL_ALWAYS_SOFTWARE": "1",
                                                    "GALLIUM_DRIVER": "llvmpipe",
                                                    "LP_NUM_THREADS": scenarios.MESA_THREADS},
                capture_output=True, text=True, timeout=10, check=False,
            )
        except (OSError, subprocess.TimeoutExpired):
            pass
        else:
            renderer = [line for line in glx.stdout.splitlines() if line.startswith(
                ("OpenGL renderer string:", "OpenGL version string:"))] or None
    return {
        "kernel": platform.release(), "machine": platform.machine(),
        "cpu_model": cpu_model, "logical_cpus": len(os.sched_getaffinity(0)),
        "mem_total": Path("/proc/meminfo").read_text().splitlines()[0].split(":", 1)[1].strip(),
        "glx_renderer": renderer,
    }


def protocol(args):
    return {
        "xvfb_screen": scenarios.SCREEN, "xvfb_dpi": 96,
        "workload_window": list(scenarios.WINDOW_SIZE),
        "qt_backend": args.qt_backend, "vout": args.vout, "mesa_threads": scenarios.MESA_THREADS,
        "base_player_args": scenarios.PLAYER_ARGS, "sample_interval_s": sampling.INTERVAL,
        "tail_period_s": sampling.TAIL_SECONDS, "poll_interval_s": scenarios.POLL,
        "ui_probe_interval_s": scenarios.UI_INTERVAL, "command_timeout_s": scenarios.COMMAND_TIMEOUT,
        "startup_timeout_s": scenarios.START_TIMEOUT, "library_timeout_s": scenarios.LIBRARY_TIMEOUT,
        "idle_s": scenarios.IDLE_TIME,
        "play_s": scenarios.PLAY_TIME, "post_action_s": scenarios.TAIL_TIME,
        "seek_hold_s": scenarios.SEEK_HOLD, "seek_targets": list(scenarios.SEEK_TARGETS),
        "style_hold_s": scenarios.STYLE_HOLD, "presets": list(scenarios.PRESETS),
        "library_tracks": fixtures.LIBRARY_SIZE,
    }


def benchmark(args):
    require("ffmpeg", "xdotool")
    if not args.under_xvfb:
        require("xvfb-run", "Xvfb", "xauth", "dbus-run-session")
        launcher = [
            "xvfb-run", "-a", "-s", f"-screen 0 {scenarios.SCREEN} -dpi 96 -nolisten tcp",
            "dbus-run-session", "--", sys.executable, str(Path(__file__).resolve()),
            *sys.argv[1:], "--under-xvfb",
        ]
        os.execvp(launcher[0], launcher)

    executable = shutil.which(args.app)
    if executable is None:
        raise ValueError(f"Terrikon executable not found: {args.app}")
    # Keep the basename of launchers whose behavior depends on argv[0].
    args.app = str(Path(executable).absolute())
    args.output = args.output.resolve()
    if args.output.exists():
        raise FileExistsError(f"Output directory already exists: {args.output}")
    corpus, manifest = fixtures.prepare(args.media_dir.resolve())
    args.output.mkdir(parents=True, exist_ok=False)
    logs = args.output / "logs"
    logs.mkdir()
    results = args.output / "results.json"
    data = {
        "schema": SCHEMA, "protocol": protocol(args), "host": host_info(), "fixtures": manifest,
        "build": {"label": args.label or args.app, "app": args.app, "extra_args": args.app_arg},
        "expected_repetitions": args.repeat, "started_utc": datetime.now(timezone.utc).isoformat(),
        "load_start": os.getloadavg(),
        "runs": [], "complete": False,
    }
    started = time.monotonic()
    selected = list(dict.fromkeys(args.scenario or scenarios.SCENARIOS))
    for repetition in range(1, args.repeat + 1):
        for name in selected:
            log = logs / f"{repetition:02d}-{name}.log"
            result = {"scenario": name, "repetition": repetition, "status": "failed",
                      "log": str(log.relative_to(args.output)), "load_start": os.getloadavg()}
            data["runs"].append(result)
            print(f"[{repetition}/{args.repeat}] {name}", flush=True)
            try:
                with tempfile.TemporaryDirectory(prefix="terrikon-perf-") as scratch:
                    scenarios.measure(args, name, corpus, Path(scratch), log, result)
            except KeyboardInterrupt:
                result.update(status="interrupted", error="Interrupted")
                raise
            except (RuntimeError, OSError, ValueError, subprocess.SubprocessError) as error:
                result.update(status="failed", error=str(error))
                print(f"  failed: {error} ({log})", file=sys.stderr, flush=True)
            finally:
                report.save(results, data)
    data.update(elapsed_s=time.monotonic() - started, load_end=os.getloadavg(), complete=True)
    report.save(results, data)
    report.print_summary(data)
    print(f"\nJSON: {results}")
    return int(any(run["status"] != "ok" for run in data["runs"]))


def interrupt(*_):
    raise KeyboardInterrupt


def main():
    if not sys.platform.startswith("linux"):
        raise SystemExit("The benchmark requires Linux and /proc.")
    signal.signal(signal.SIGTERM, interrupt)
    args = parse_args()
    try:
        if args.command == "prepare":
            require("ffmpeg")
            corpus, _ = fixtures.prepare(args.media_dir.resolve())
            print(f"Verified corpus: {corpus}")
            return 0
        if args.command == "run":
            return benchmark(args)
        return report.compare(args, SCHEMA)
    except (ValueError, OSError, KeyError, subprocess.SubprocessError) as error:
        print(f"bench.py: {error}", file=sys.stderr)
        return 2
    except KeyboardInterrupt:
        print("bench.py: interrupted", file=sys.stderr)
        return 130


if __name__ == "__main__":
    sys.exit(main())
