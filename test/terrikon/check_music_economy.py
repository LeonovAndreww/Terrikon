#!/usr/bin/env python3
"""Exercise automatic and manual music economy mode in a running player."""

import argparse
import json
import time

from tk import send


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=4213)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--software", action="store_true")
    group.add_argument("--accelerated", action="store_true")
    parser.add_argument(
        "--check-animation", action="store_true",
        help="require audio samples on the active economy-mode visualizer",
    )
    args = parser.parse_args()

    def js(expression):
        response = json.loads(send("eval " + " ".join(expression.splitlines()), args.port))
        if "error" in response:
            raise RuntimeError(response["error"])
        return response.get("value")

    state_script = """(function() {
      const state = {};
      function walk(item) {
        if (typeof item.economyRendering === "boolean" && typeof item.level === "number"
            && item.visible) {
          state.economy = item.economyRendering;
          state.level = item.level;
        }
        if (String(item).startsWith("DualKawaseBlur"))
          state.blur = item.visible && item.source !== null;
        for (const child of item.children || [])
          walk(child);
      }
      walk(root);
      return JSON.stringify(state);
    })()"""

    def expect(economy):
        wanted = {"economy": economy, "blur": not economy}
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            result = json.loads(js(state_script))
            if all(result.get(key) == value for key, value in wanted.items()):
                return
            time.sleep(0.05)
        raise RuntimeError(f"Music scene should be {wanted}; got {result}")

    def expect_audio_samples():
        deadline = time.monotonic() + 5
        first_level = None
        while time.monotonic() < deadline:
            state = json.loads(js(state_script))
            level = state.get("level", 0)
            if state.get("economy") and level > 0.001:
                if first_level is None:
                    first_level = level
                elif abs(level - first_level) > 0.001:
                    return
            time.sleep(0.1)
        raise RuntimeError(f"Economy visualizer did not follow the playing audio: {state}")

    old = js("Visualizer.economyMode")
    try:
        js("MainCtx.playerView = true; Visualizer.background = 0; Visualizer.style = 2")
        js("Visualizer.economyMode = false")
        expect(args.software)
        js("Visualizer.economyMode = true")
        expect(True)
        if args.check_animation:
            expect_audio_samples()
        js("Visualizer.economyMode = false")
        expect(args.software)
    finally:
        js(f"Visualizer.economyMode = {json.dumps(old)}")
    print("PASS: renderer policy and manual toggle agree with the music backdrop")


if __name__ == "__main__":
    main()
