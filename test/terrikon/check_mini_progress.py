#!/usr/bin/env python3
"""Check a running Terrikon's mini seek bar on a library page."""

import argparse
import json

from tk import send


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=4213)
    args = parser.parse_args()
    script = """(function() {
      function findSlider(item) {
        if (typeof item.playbackPosition === "function")
          return item;
        for (const child of item.children || []) {
          const slider = findSlider(child);
          if (slider)
            return slider;
        }
        return null;
      }
      const slider = findSlider(root);
      if (!slider || !slider.visible || !slider.pixelAlignedPlaybackProgress
          || !slider._passivePlaybackProgress)
        throw new Error("Play a track on a library page with the pointer away from the seek bar");
      const width = slider.availableWidth;
      const position = 0.5051;
      const aligned = slider.playbackPosition(position);
      const nearby = slider.playbackPosition((position + aligned) / 2);
      const advanced = slider.playbackPosition(position + 1 / width);
      return JSON.stringify({
        width, position, aligned, nearby, advanced,
        endpoints: [slider.playbackPosition(0), slider.playbackPosition(1)]
      });
    })()"""
    response = json.loads(send("eval " + " ".join(script.splitlines()), args.port))
    if "error" in response:
        raise SystemExit(response["error"])
    values = json.loads(response["value"])
    if not (
        values["width"] > 10
        and values["aligned"] <= values["position"]
        and values["position"] - values["aligned"] <= 1 / values["width"]
        and abs(values["nearby"] - values["aligned"]) < 1e-9
        and values["advanced"] != values["aligned"]
        and values["endpoints"] == [0, 1]
    ):
        raise SystemExit(f"Unexpected mini progress steps: {values}")
    print("PASS: passive pixel steps and exact endpoints")


if __name__ == "__main__":
    main()
