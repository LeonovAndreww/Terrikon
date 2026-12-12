# Terrikon performance benchmark

Run from the repository root with Python 3.9+, FFmpeg with `libx264` and
`libx265`, Xvfb, xauth, xdotool, and dbus-run-session. Use a built Terrikon
with the Qt interface, X11 video output, and media library. `glxinfo` is
optional and records the Mesa renderer. Run as the same unprivileged user
that owns the build.

```sh
test/terrikon/perf/bench.py run --app /path/to/terrikon/terrikon \
    --label before --output /path/to/perf-before
```

`--app` accepts a binary or a launcher that sets the build's library and
plugin paths and ends in `exec`. The launcher starts inside the temporary
profile directory, so resolve its paths from its location or use absolute
paths. Pass the launcher from the installed package
when available. For an unpackaged build, a launcher can use this layout
with absolute paths to the stage, the Qt installation, and the directory
that contains `libmedialibrary.so.0`.

```sh
#!/bin/sh
app=/path/to/stage/opt/terrikon
qt=/path/to/qt
ml=/path/to/medialibrary/lib
export LD_LIBRARY_PATH="$app/lib:$app/lib/vlc:$qt/lib:$ml"
export QT_PLUGIN_PATH="$qt/plugins"
export QML_IMPORT_PATH="$qt/qml" QML2_IMPORT_PATH="$qt/qml"
export VLC_PLUGIN_PATH="$app/lib/vlc/plugins"
exec "$app/bin/terrikon" "$@"
```

The output directory must be new. The command starts
a private 1600×1050 Xvfb display and D-Bus session. Every scenario uses a
separate player process, temporary XDG profile, and authenticated loopback
automation. Audio output uses VLC's dummy module.

The first run generates about 0.5 GiB of media. Encoding can take several
minutes. Subsequent runs verify and reuse the corpus in
`${XDG_CACHE_HOME:-$HOME/.cache}/terrikon-perf`. Use `--media-dir DIRECTORY`
to share a cache between builds or put it on a specific disk. Run
`bench.py prepare --media-dir DIRECTORY` to generate it before reserving a
benchmark slot. The recipe uses deterministic synthetic sources, fixed GOPs
and encoder settings, and hashes every file. Results include the FFmpeg build
and the media hashes. A different encoder build or CPU architecture can
produce different bytes. Reuse the same corpus when comparing builds.

```sh
test/terrikon/perf/bench.py run --app /path/to/new/terrikon/terrikon \
    --label after --output /path/to/perf-after
test/terrikon/perf/bench.py compare /path/to/perf-before/results.json \
    /path/to/perf-after/results.json --all
```

The default is three sequential repetitions of each scenario. Use repeated
`--scenario NAME` flags to run or compare a subset, and `--repeat N` to
control repetitions. Use `--app-arg=--some-option` to pass build-specific
arguments. The fixed playback and isolation arguments follow extra arguments.
Indexing 300 tracks can take several minutes per repetition on slower hosts.
For builds that include the updater, pass
`--app-arg=--no-qt-updates-notif` to avoid a background update request.
A failed scenario retains its player log and any samples collected so far.
The run exits nonzero if any scenario fails. The JSON is updated after each
scenario and marked complete after the suite finishes. A comparison uses
completed, successful repetitions for scenarios present on both sides.
Use the same benchmark script for the two builds.

## Scenarios

| Name | Measured phase and completion |
| --- | --- |
| `startup` | Process launch through eight seconds after the QML home and a mapped X11 main window are ready. |
| `idle` | 60 seconds from a ready window, with no input playing. |
| `1080p` | Opening and then 25 seconds of playback after the first valid statistics for a 240-second, 1920×1080, 24 fps H.264/AAC clip. |
| `4k` | The same playback sequence for a 48-second, 3840×2160, 24 fps HEVC/AAC clip. |
| `seeks` | Eight alternating forward and backward jumps across the H.264 clip, with a two-second hold at each target and an eight-second hold after the sequence. The phase starts after opening the clip. |
| `music` | Opening the 90-second FLAC, verifying that its attached PNG cover loads and the ring visualizer is visible, then playing for 25 seconds. |
| `library` | Adding a fresh folder of 300 uniquely tagged FLAC tracks through the folder lookup handler and opening Music → Tracks. Waits until all 300 tracks appear and the library is idle, then holds for eight seconds. |
| `styles` | On the playing music view, opens native preferences and previews Mono, Frosted, Fluid, Layered, Classic, and Layered. Holds each for two seconds, saves Layered, and measures another eight seconds with the dialog closed. |

The playback, seek, library, and styles scenarios resize the ready window
to 960×640. Startup time in every row uses the fresh window's initial size.

## Metrics and spread

- **Window ready** is elapsed time from process launch until the QML interface
  answers and X11 shows a mapped window. Readiness is polled every 250 ms.
  Each launch has an empty player profile and process. Linux's page cache
  stays in place, as do caches shared by the OS. This is a cold application
  start with uncontrolled OS cache state.
- **RSS and PSS** are summed over VLC and helpers in the same process group,
  using Linux `smaps_rollup`. RSS counts each process's resident mappings and
  can count a shared page several times. PSS divides shared pages between
  their mappers. The peak is the highest sampled value. The tail is the
  median over the last five seconds of the phase. The sampler targets a
  500 ms cadence throughout the phase and can miss shorter peaks. If
  `smaps_rollup` is missing or inaccessible, RSS falls back to `stat`.
  PSS uses the available samples in each window and is unavailable if the
  window has none. Read `pss_sample_count` and `tail_pss_sample_count` in
  the JSON alongside the total counts to check coverage.
- **CPU** uses the group members' user and kernel ticks, including reaped
  children. CPU time is measured between the phase endpoints. The mean is
  CPU time divided by elapsed wall time, with 100% equal to one logical
  CPU. Xvfb, the runner, and other process groups are outside these totals.
  A helper that changes process group is also outside these totals. Process
  exits racing with a procfs read can perturb a sample.
- **Video frames** are deltas from VLC's input statistics after playback
  produces its first valid counters. Decoded, displayed, late and lost
  pictures are recorded independently. Some decoded frames can be queued,
  late, or discarded during seeks. Use the lost counter for VLC-reported
  losses. The displayed counter comes from the video output, without an
  external check of monitor presentation. The music scenarios record audio
  counters in the JSON.
- **Media open** runs from the playlist request to playback with valid
  statistics. **Library index** ends at the complete track view and idle
  library. **Seek p95** measures requests to the player clock reaching each
  target within two seconds. **Style apply p95** measures the preference
  request to the new effective preset, with the reported property as the
  completion point.
- **UI RTT** is the round trip for an authenticated QML evaluation, sampled
  roughly once per second. It measures responsiveness of the Qt event loop
  plus loopback transport and request processing. The interval ends at the
  automation reply. Percentiles use successful replies. Timeouts have a
  separate counter and per-probe entries in the JSON. Synchronous automation
  can extend the wall time of a phase on a busy Qt event loop. The JSON
  records actual phase durations and frame counts.

The table and JSON show each metric's median and observed min–max across
repetitions. Comparison classifies a delta as noise if the observed ranges
overlap or its magnitude is within the greater of 5% of the before median
and the absolute floor. The floors are 5 MiB for memory, one percentage point
for mean CPU, 5 frames for video counts, and 2 ms for UI RTT. Floors for the
other metrics are listed in `report.py`. The comparison prints the effective
numeric cutoff in each metric's units. Use `--noise-percent` to change the
relative threshold and `--all` to see deltas within noise. These rules are
heuristic. The ranges describe the runs you collected.

## Interpreting Xvfb results

The default uses Qt Quick OpenGL on Mesa llvmpipe, with two raster workers,
CPU decoding, and VLC's X11 video output. `--qt-backend software` exercises
the Qt Quick software path. `--vout` can select another VLC video output.
Run both builds with matching settings. Comparison checks the recorded
protocol, host traits, media hashes, and observed Qt graphics API.
`--allow-mismatch` makes intentional differences explicit.

Xvfb and llvmpipe use CPU rendering and host RAM in place of a physical GPU
and its graphics memory. Video copies, shader workloads, and frame losses
can differ substantially from a desktop session. Keep host load and
concurrent player runs comparable. The JSON captures load averages for
diagnosis, and the player logs help explain failures and rendering warnings.

## Runner tests

```sh
python3 -B test/terrikon/perf/check_perf.py
```
