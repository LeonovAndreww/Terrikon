#!/usr/bin/env python3
"""Check the rate UI against a running Terrikon input and audio clock.

Open a seekable clip of at least 30 seconds at 1x with sound before
running this check. Use an isolated player profile and an audio output
with a playback clock; the dummy aout cannot reproduce this regression.
"""
import argparse
import json
import time

from tk import send


def check_rate_control(port):
    def command(request):
        result = json.loads(send(request, port, timeout=3))
        if isinstance(result.get("error"), str):
            raise RuntimeError(result["error"])
        return result

    def expression(script):
        return command("eval " + script).get("value")

    def rates():
        engine = command("player")
        if engine["state"] != "playing":
            raise RuntimeError("Terrikon must remain in the playing state")
        return engine["rate"], expression("Player.rate")

    def wait_for(target):
        deadline = time.monotonic() + 2
        while time.monotonic() < deadline:
            observed = rates()
            if observed == (target, target):
                return
            time.sleep(0.02)
        raise AssertionError(f"Requested {target}x, observed input and UI rates {observed}")

    def hold(target, seconds):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            observed = rates()
            if observed != (target, target):
                raise AssertionError(
                    f"Input and UI reverted after accepting {target}x: {observed}"
                )
            time.sleep(0.025)

    if not expression("Player.ratechangable"):
        raise RuntimeError("The open media must allow playback-rate changes")
    wait_for(1)
    for duration in (0.45, 0.75, 1.10):
        expression("Player.rate = 2")
        wait_for(2)
        hold(2, duration)
        expression("Player.rate = 1")
        wait_for(1)
        hold(1, 0.35)

    # Both requests enter the same GUI turn. The second request must
    # not be rejected just because 1x was the last acknowledged value.
    expression("(function() { Player.rate = 2; Player.rate = 1; })()")
    deadline = time.monotonic() + 2
    stable_since = None
    while time.monotonic() < deadline:
        now = time.monotonic()
        if rates() == (1, 1):
            stable_since = now if stable_since is None else stable_since
            if now - stable_since >= 0.5:
                return
        else:
            stable_since = None
        time.sleep(0.02)
    raise AssertionError("The final 1x request did not settle")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=4213)
    args = parser.parse_args()
    check_rate_control(args.port)
    print("PASS: acknowledged rate stays stable and the last request wins")


if __name__ == "__main__":
    main()
