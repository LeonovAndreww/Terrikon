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
    args = parser.parse_args()

    def js(expression):
        response = json.loads(send("eval " + " ".join(expression.splitlines()), args.port))
        if "error" in response:
            raise RuntimeError(response["error"])
        return response.get("value")

    state_script = """(function() {
      const state = {};
      function walk(item) {
        if (typeof item.economyRendering === "boolean" && item.visible)
          state.economy = item.economyRendering;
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
            if result == wanted:
                return
            time.sleep(0.05)
        raise RuntimeError(f"Music scene should be {wanted}; got {result}")

    old = js("Visualizer.economyMode")
    try:
        js("MainCtx.playerView = true; Visualizer.background = 0; Visualizer.style = 2")
        js("Visualizer.economyMode = false")
        expect(args.software)
        js("Visualizer.economyMode = true")
        expect(True)
        js("Visualizer.economyMode = false")
        expect(args.software)
    finally:
        js(f"Visualizer.economyMode = {json.dumps(old)}")
    print("PASS: renderer policy and manual toggle agree with the music backdrop")


if __name__ == "__main__":
    main()
