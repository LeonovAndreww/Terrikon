# Terrikon performance benchmark

Requirements: Linux, Python 3.11+, an FFmpeg build with libx264, libx265
and libmp3lame, Xvfb, and a Terrikon build with Qt automation and the
media library. For a Meson build, enable X11/XCB for video under Xvfb.
Supply the same CPU affinity and display settings for both revisions.

From the repository root:

```sh
python3 test/terrikon/perf/bench.py run \
  --build /path/to/baseline-build --fixtures /tmp/terrikon-media \
  --output /tmp/terrikon-before.json --label baseline
python3 test/terrikon/perf/bench.py run \
  --build /path/to/candidate-build --fixtures /tmp/terrikon-media \
  --output /tmp/terrikon-after.json --label candidate
python3 test/terrikon/perf/bench.py compare \
  /tmp/terrikon-before.json /tmp/terrikon-after.json --noise-percent 5
```

The runner starts an isolated Xvfb with `xvfb-run`. If the environment
already supplies a private Xvfb, pass `--under-display`. A headless build
may need `--compositor dummy --vout xcb_x11` (expands to a separate video
window). Use the same settings for both runs. The default UI backend is
Qt Quick Software; `--backend rhi` allows the normal renderer with
software OpenGL requested for reproducibility. Check logs to ensure it
uses the intended renderer. No claim about real GPUs follows from this.

The fixtures are generated once and verified by content hash before each
run. Default cases: 1080p AVC and 4K HEVC, eight seeks, music with a
cover and ring visualization, a new library with 400 tagged tracks and
its track list, and live material changes. Startup stops at a visible
window with a responsive QML query; idle is one minute. Each scenario
uses a new temporary profile. The normal configuration, library and
queue are not reused. `--quick` is useful for smoke testing, not for
comparing performance to a normal run.

- **RSS/PSS:** process measurements from Linux `/proc`, in KiB. Peak
  is the maximum sampled value; stable memory is the final-quarter
  median. These numbers exclude Xvfb and the media helper processes.
  A sample can miss very short spikes. PSS is omitted when unavailable.
- **CPU:** user + system CPU time over elapsed time, as a percentage
  of one logical core. Multiple active threads can exceed 100%.
- **Startup:** process launch to a visible, responsive interface in a
  clean profile. OS page caches are not forcibly flushed. Keep their
  treatment identical between repeated measurements.
- **Video:** deltas of the player's displayed, lost, late and decoded
  counters. Missing, reset or all-zero presentation is not a passing
  frame measurement. Late frames are not necessarily dropped.
- **UI:** local automation round-trip latency, not input-to-render
  latency. Seek time is sampled until the player reports near the
  requested position. Library time measures discovery and visible
  track view separately. All fixture entries are checked only after
  shutdown, so the verifier cannot lock the live SQLite database.

Each result keeps trial-level metrics and separate logs even when one
scenario fails. An existing result is never overwritten. The fixture
manifest, binary hashes (including the Qt plugin for Meson builds)
and relevant run settings are recorded. Comparison refuses mismatched
hosts/settings, requires three trials to make a noise assessment, and
uses the greater of the requested threshold and twice either observed
median absolute deviation; overlapping ranges are still treated as
noise. This is descriptive, not a statistical significance test.

```sh
python3 -m unittest discover -s test/terrikon/perf
```
