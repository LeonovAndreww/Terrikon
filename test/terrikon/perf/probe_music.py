"""Count Qt Quick swaps under Xvfb independently of the timed performance suite."""

import argparse
import json
from pathlib import Path
from tempfile import TemporaryDirectory
from time import sleep

import measure
import media
import player
import scenarios


PROBE = """
import QtQuick
Item {
    id: probe
    objectName: "perfSwaps"
    property int swaps: 0
    Connections {
        target: probe.Window.window
        function onFrameSwapped() { probe.swaps++ }
    }
}
"""


def sample(instance, track):
    instance.wait_ready()
    instance.prepare()
    sleep(5)
    scenarios.playback(instance, track, False)
    instance.js(f"!!Qt.createQmlObject({json.dumps(PROBE)}, root)")
    counter = "root.children.find(o => o.objectName === 'perfSwaps').swaps"
    player.until("first Qt frame", lambda: instance.js(counter) > 0)
    sleep(3)
    with measure.Measurement(instance) as meter:
        start = instance.js(counter)
        meter.begin_cpu()
        meter.observe(scenarios.PLAY_SECONDS)
        frames = instance.js(counter) - start
        meter.end_cpu()
    if frames <= 0 or not scenarios.playing(instance) or not scenarios.visualizer(instance):
        raise RuntimeError("Playback or the visualizer stopped")
    return dict(swaps=frames, seconds=round(meter.seconds, 3),
                swaps_per_second=round(frames / meter.seconds, 2),
                cpu_ms_per_swap=round(1000 * meter.cpu / frames, 2))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stages", type=Path, nargs="+", help="staging roots in measurement order")
    parser.add_argument("--qt", type=Path, default=Path.home() / "terrikon-app/terrikon/qt")
    args = parser.parse_args()
    with TemporaryDirectory() as directory:
        folder = Path(directory)
        track = folder / "cover.flac"
        media.music(track)
        for stage in args.stages:
            app, env = player.staged(stage.resolve(), args.qt.resolve())
            log = folder / "player.log"
            try:
                with player.launch(app, env, log) as instance:
                    metrics = sample(instance, track)
            except Exception:
                if log.exists():
                    print(log.read_text(errors="replace"))
                raise
            print(json.dumps(dict(stage=str(stage), **metrics)), flush=True)


if __name__ == "__main__":
    main()
