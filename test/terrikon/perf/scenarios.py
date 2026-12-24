"""Drive the installed Qt player through the benchmark scenarios."""

from contextlib import contextmanager
import json
import os
from pathlib import Path
import secrets
import signal
import socket
import subprocess
import sys
import time

from fixtures import HD, LIBRARY, LIBRARY_SIZE, MUSIC, UHD
from sampling import percentile, Sampler, summarize

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import tk


SCREEN = "1600x1050x24"
WINDOW_SIZE = (960, 640)
PLAYER_ARGS = [
    "--intf=qt", "--no-one-instance", "--no-one-instance-when-started-from-file",
    "--no-qt-privacy-ask", "--no-metadata-network-access", "--no-qt-video-autoresize",
    "--aout=dummy", "--dec-dev=none",
]
MESA_THREADS = "2"
START_TIMEOUT = 90
COMMAND_TIMEOUT = 5
POLL = 0.25
UI_INTERVAL = 1.0
IDLE_TIME = 60
PLAY_TIME = 25
TAIL_TIME = 8
SEEK_HOLD = 2.0
SEEK_TARGETS = (0.71, 0.18, 0.87, 0.36, 0.64, 0.09, 0.81, 0.27)
PRESETS = ("classic", "mono", "frosted", "fluid", "layered")
STYLE_HOLD = 2.0
LIBRARY_TIMEOUT = 480
VIDEO_COUNTERS = ("decodedVideo", "displayed", "late", "lost")
AUDIO_COUNTERS = ("decodedAudio", "played", "lostAudio")


class AutomationError(RuntimeError):
    pass


class Player:
    def __init__(self, process, port, started_at):
        self.process = process
        self.port = port
        self.started_at = started_at
        self.latencies = []
        self.next_probe = None

    def check_alive(self):
        code = self.process.poll()
        if code is not None:
            raise AutomationError(f"Terrikon exited with status {code}")

    def send(self, command):
        self.check_alive()
        result = json.loads(tk.send(command, self.port, timeout=COMMAND_TIMEOUT))
        if isinstance(result.get("error"), str):
            raise AutomationError(f"{command}: {result['error']}")
        return result

    def evaluate(self, expression):
        return self.send(f"eval {expression}").get("value")

    def object(self, expression):
        value = self.evaluate(f"JSON.stringify({expression})")
        if not isinstance(value, str):
            raise AutomationError(f"No JSON value for {expression}")
        return json.loads(value)

    def prop(self, item, name):
        reply = self.send(f"get {item} {name}")
        return reply.get(name)

    def start_probes(self):
        self.next_probe = time.monotonic()

    def probe(self):
        now = time.monotonic()
        if self.next_probe is None or now < self.next_probe:
            return
        self.next_probe = now + UI_INTERVAL
        latency = {"t_s": now - self.started_at}
        try:
            if self.evaluate("1") != 1:
                raise AutomationError("Unexpected UI probe response")
        except TimeoutError:
            latency["timeout"] = True
        latency["ms"] = (time.monotonic() - now) * 1000
        self.latencies.append(latency)

    def wait(self, condition, description, timeout=15, retry=()):
        deadline = time.monotonic() + timeout
        last_error = None
        transient = (TimeoutError,) + retry
        while time.monotonic() < deadline:
            self.check_alive()
            try:
                result = condition()
                if result:
                    return result
            except transient as error:
                last_error = error
            self.probe()
            time.sleep(POLL)
        suffix = f" ({last_error})" if last_error else ""
        raise AutomationError(f"Timed out waiting for {description}{suffix}")

    def hold(self, seconds):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            self.check_alive()
            self.probe()
            time.sleep(max(0, min(POLL, end - time.monotonic())))

    def ready(self):
        def visible():
            state = self.object(
                "({visible:MainCtx.intfMainWindow.visible, path:History.viewPath,"
                "api:GraphicsInfo.api})"
            )
            if not state["visible"] or not state["path"]:
                return None
            # The automation endpoint can answer before the real X11 window maps.
            windows = subprocess.run(
                ["xdotool", "search", "--onlyvisible", "--maxdepth", "1", "--pid",
                 str(self.process.pid)],
                capture_output=True, timeout=3, check=False,
            )
            return state if windows.returncode == 0 and windows.stdout.strip() else None

        return self.wait(visible, "the mapped main window and QML", START_TIMEOUT,
                         retry=(OSError, ValueError, AutomationError, subprocess.TimeoutExpired))

    def size_for_workload(self):
        width, height = WINDOW_SIZE
        self.evaluate("(function(w){ w.x=24; w.y=36; "
                      f"w.width={width}; w.height={height};"
                      " })(MainCtx.intfMainWindow)")
        self.wait(lambda: self.object("[MainCtx.intfMainWindow.width,"
                                     "MainCtx.intfMainWindow.height]") == [width, height],
                  "fixed workload window size")

    def state(self, path):
        state = self.send("player")
        if state["error"]:
            raise AutomationError(f"VLC playback error for {path.name}")
        if state.get("uri") != path.as_uri() or state["state"] != "playing":
            return None
        return state

    def stats(self, video):
        stats = self.object("Player.stats")
        counters = VIDEO_COUNTERS + AUDIO_COUNTERS if video else AUDIO_COUNTERS
        # Player.stats is only populated by VLC once the input posts statistics.
        # Reject an uninitialized or implausible snapshot while waiting for it.
        if (not isinstance(stats, dict)
                or any(type(stats.get(key)) is not int or not 0 <= stats[key] < 1_000_000
                       for key in counters)
                or stats.get("decodedVideo" if video else "decodedAudio", 0) <= 0):
            return None
        return {key: stats[key] for key in counters}

    def open(self, path, video):
        started = time.monotonic()
        self.evaluate(f"MainPlaylistController.append([{json.dumps(path.as_uri())}],true)")
        self.wait(lambda: self.state(path), f"{path.name} to start playing", 35)
        self.evaluate("MainCtx.playerView=true")
        stats = self.wait(lambda: self.stats(video), f"statistics for {path.name}", 20)
        return stats, (time.monotonic() - started) * 1000

    def music(self, path):
        self.evaluate("Visualizer.style=1")
        stats, open_ms = self.open(path, video=False)

        def visualization():
            visible = self.send("items visualizer")["items"]
            return (any(item.get("id") == "visualizer" for item in visible)
                    and self.prop("visualizer", "style") == 1
                    and self.prop("cover", "status") in ("Ready", 1)
                    and self.prop("visualizer", "level") > 0)

        self.wait(visualization, "the ring visualizer and cover art", 25,
                  retry=(AutomationError,))
        return stats, open_ms


def stop_group(process):
    try:
        os.killpg(process.pid, signal.SIGTERM)
    except ProcessLookupError:
        pass
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        pass
    # Also cover a launcher that exited or left a helper running after shutdown.
    try:
        os.killpg(process.pid, signal.SIGKILL)
    except ProcessLookupError:
        pass
    process.wait()


@contextmanager
def launch(args, profile, log_path):
    xdg = {}
    for name, variable in (("config", "XDG_CONFIG_HOME"), ("data", "XDG_DATA_HOME"),
                           ("cache", "XDG_CACHE_HOME"), ("state", "XDG_STATE_HOME"),
                           ("runtime", "XDG_RUNTIME_DIR")):
        directory = profile / name
        directory.mkdir(mode=0o700)
        xdg[variable] = str(directory)
    with socket.socket() as reservation:
        reservation.bind(("127.0.0.1", 0))
        port = reservation.getsockname()[1]
    token = secrets.token_hex(32)
    original_token = os.environ.get("TERRIKON_AUTOMATION_TOKEN")
    os.environ["TERRIKON_AUTOMATION_TOKEN"] = token
    env = os.environ | xdg
    for name in ("TERRIKON_SELFTEST", "QT_QUICK_BACKEND", "QT_SCALE_FACTOR",
                 "QT_SCREEN_SCALE_FACTORS", "QT_DEVICE_PIXEL_RATIO", "QT_STYLE_OVERRIDE"):
        env.pop(name, None)
    env.update(
        HOME=str(profile), LC_ALL="C.UTF-8", LANGUAGE="C", QT_QPA_PLATFORM="xcb",
        QT_XCB_GL_INTEGRATION="xcb_egl",
        QSG_RHI_BACKEND="opengl", LIBGL_ALWAYS_SOFTWARE="1", GALLIUM_DRIVER="llvmpipe",
        LP_NUM_THREADS=MESA_THREADS, TERRIKON_AUTOMATION=str(port),
    )
    if args.qt_backend == "software":
        env["QT_QUICK_BACKEND"] = "software"
    try:
        with log_path.open("wb") as log:
            started = time.monotonic()
            process = subprocess.Popen(
                [args.app, *args.app_arg, *PLAYER_ARGS, f"--vout={args.vout}"],
                env=env, cwd=profile, stdin=subprocess.DEVNULL, stdout=log, stderr=log,
                start_new_session=True,
            )
            try:
                with Sampler(process.pid, started) as sampler:
                    yield Player(process, port, started), sampler
            finally:
                stop_group(process)
    finally:
        if original_token is None:
            os.environ.pop("TERRIKON_AUTOMATION_TOKEN", None)
        else:
            os.environ["TERRIKON_AUTOMATION_TOKEN"] = original_token


def playback_result(player, path, video, first, open_ms):
    state = player.state(path)
    if not state:
        raise AutomationError(f"{path.name} is no longer playing")
    last = player.stats(video)
    if last is None:
        raise AutomationError(f"Missing final playback statistics for {path.name}")
    delta = {key: last[key] - first[key] for key in first}
    if any(value < 0 for value in delta.values()):
        raise AutomationError("VLC input counters reset during playback")
    if delta["decodedAudio"] <= 0:
        raise AutomationError("No audio decoded in the measured playback interval")
    if video and (delta["decodedVideo"] <= 0 or delta["displayed"] <= 0):
        raise AutomationError("No video decoded or displayed in the measured playback interval")
    metrics = {"media_open_ms": open_ms}
    if video:
        metrics.update(video_decoded=delta["decodedVideo"], video_displayed=delta["displayed"],
                       video_late=delta["late"], video_lost=delta["lost"])
    return metrics, {"stats_start": first, "stats_end": last, "stats_delta": delta,
                     "media_position_end_s": state["time"]}


def playback(player, path, video):
    first, open_ms = player.open(path, video=True) if video else player.music(path)
    player.hold(PLAY_TIME)
    return playback_result(player, path, video, first, open_ms)


def seek(player, path, first, open_ms):
    state = player.state(path)
    if not state or not state["seekable"] or state["length"] <= 0:
        raise AutomationError("The H.264 fixture is not seekable")
    results = []
    for fraction in SEEK_TARGETS:
        target = state["length"] * fraction
        issued = time.monotonic()
        player.evaluate(f"Player.position={fraction}")
        landed = player.wait(
            lambda: (p if (p := player.state(path)) and abs(p["time"] - target) < 2.0 else None),
            f"playback to resume near {target:.1f} s", 15,
        )
        results.append({"target_s": target, "observed_s": landed["time"],
                        "ms": 1000 * (time.monotonic() - issued)})
        player.hold(SEEK_HOLD)
    player.hold(TAIL_TIME)
    metrics, details = playback_result(player, path, True, first, open_ms)
    metrics["seek_p95_ms"] = percentile([item["ms"] for item in results], 0.95)
    details["seeks"] = results
    return metrics, details


def library(player, path):
    if not player.evaluate("MainCtx.mediaLibraryAvailable && !!dropFolders.item"):
        raise AutomationError("Build or profile has no usable media library")
    started = time.monotonic()
    player.evaluate(f"MainCtx.mediaLibrary.lookUpFolder({json.dumps(path.as_uri())}, true)")
    player.evaluate('History.push(["music","tracks"])')

    def indexed():
        count = player.prop("tracklistdisplay_id", "count")
        state = player.object("({idle:MainCtx.mediaLibrary.idle,"
                              "discovery:MainCtx.mediaLibrary.discoveryPending,"
                              "progress:MainCtx.mediaLibrary.parsingProgress})")
        return {"tracks": count, **state} if (
            count == LIBRARY_SIZE and state["idle"] and not state["discovery"]
        ) else None

    done = player.wait(indexed, f"all {LIBRARY_SIZE} tracks in the library UI",
                       LIBRARY_TIMEOUT, retry=(AutomationError,))
    elapsed = (time.monotonic() - started) * 1000
    player.hold(TAIL_TIME)
    return {"library_index_ms": elapsed}, done


def styles(player, path, first, open_ms):
    player.send("key Ctrl+P")

    def preferences():
        widgets = player.send("widgets Simple Preferences")["widgets"]
        combo = next((item["ref"] for item in widgets
                      if item["type"] == "QComboBox"
                      and player.prop(f"ref:{item['ref']}", "objectName")
                      == "playerSurfacePresetCombo"), None)
        save = next((item["ref"] for item in widgets if item["text"] == "&Save"), None)
        return (combo, save) if combo is not None and save is not None else None

    combo, save = player.wait(preferences, "Player material controls")
    results = []
    initially = player.evaluate("MainCtx.playerSurfacePreset")
    for preset in (*PRESETS[1:], PRESETS[0], PRESETS[-1]):
        started = time.monotonic()
        player.send(f"set ref:{combo} currentIndex {PRESETS.index(preset)}")
        player.wait(lambda: player.evaluate("MainCtx.playerSurfacePreset") == preset,
                    f"{preset} appearance preview")
        results.append({"preset": preset, "ms": 1000 * (time.monotonic() - started)})
        player.hold(STYLE_HOLD)
    player.send(f"click ref:{save}")
    player.wait(lambda: not player.send("widgets Simple Preferences")["widgets"],
                "preferences to close after Save")
    player.hold(TAIL_TIME)
    if player.evaluate("MainCtx.playerSurfacePreset") != PRESETS[-1]:
        raise AutomationError("Player material did not survive closing preferences")
    metrics, details = playback_result(player, path, False, first, open_ms)
    metrics["style_apply_p95_ms"] = percentile([item["ms"] for item in results], 0.95)
    details.update(initial_preset=initially, changes=results, saved_preset=PRESETS[-1])
    return metrics, details


SCENARIOS = ("startup", "idle", "1080p", "4k", "seeks", "music", "library", "styles")


def measure(args, name, corpus, profile, log_path, result):
    with launch(args, profile, log_path) as (player, sampler):
        try:
            ready = player.ready()
            startup_ms = 1000 * (time.monotonic() - player.started_at)
            result.update(startup_ms=startup_ms, qt_graphics_api=ready["api"])
            setup = None
            if name not in ("startup", "idle"):
                player.size_for_workload()
            if name == "seeks":
                setup = player.open(corpus / HD, video=True)
            elif name == "styles":
                setup = player.music(corpus / MUSIC)
            start = ({"t_s": 0.0, "cpu_ticks": 0} if name == "startup"
                     else sampler.checkpoint())
            player.start_probes()
            metrics, details = {}, {}
            if name == "startup":
                player.hold(TAIL_TIME)
            elif name == "idle":
                player.hold(IDLE_TIME)
                if player.send("player")["state"] != "stopped":
                    raise AutomationError("Playback started during the idle scenario")
            elif name in ("1080p", "4k", "music"):
                path = corpus / {"1080p": HD, "4k": UHD, "music": MUSIC}[name]
                metrics, details = playback(player, path, video=name != "music")
            elif name == "seeks":
                metrics, details = seek(player, corpus / HD, *setup)
            elif name == "library":
                metrics, details = library(player, corpus / LIBRARY)
            elif name == "styles":
                metrics, details = styles(player, corpus / MUSIC, *setup)
            end = sampler.checkpoint()
            if sampler.error:
                raise sampler.error
            resources, phase = summarize(sampler.samples, start, end)
            successful = [entry["ms"] for entry in player.latencies if not entry.get("timeout")]
            metrics.update(resources, startup_ms=startup_ms,
                           ui_rtt_p50_ms=percentile(successful, 0.5),
                           ui_rtt_p95_ms=percentile(successful, 0.95),
                           ui_timeouts=sum(bool(entry.get("timeout")) for entry in player.latencies))
            result.update(metrics=metrics, details=details, phase=phase, status="ok")
        finally:
            result.update(samples=sampler.samples, ui_probes=player.latencies)
