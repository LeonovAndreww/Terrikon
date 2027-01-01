# Terrikon tests on Windows

PowerShell 5.1 scripts that drive a built Terrikon without the mouse, through
Windows UI Automation (controls by their accessible name or id) and the rc
interface, and watch the process as Task Manager would: not responding windows,
memory, handles, threads, processes left after quitting, files still held.

They expect the layout used to build Terrikon here (`E:\VLC-fork\terrikon`,
test media in `E:\VLC-fork\pipeline-test`); change the paths at the top of each
script for another one. Tests run a copy of the installed build
(`E:\VLC-fork\terrikon-test`, refreshed by `Sync-TkCopy`) with a `portable`
folder next to it, so VLC keeps the settings, media library and history of
the tests there and leaves the user's alone (overriding `%APPDATA%` does not
do it: VLC asks Windows for the folder). `Start-Tk -RealProfile` runs the
installed build with the real profile.

The sandbox the scripts may run in neither sees the user's mapped network
drives nor waits on the network, and synthetic input (SendInput) does not
reach the player from it: network tests (`unc-hang.ps1`) run outside it.

- `tk.psm1`: `Start-Tk`, `Stop-Tk` (reports what is left running), `Send-Tk`
  (rc commands), `Find-Tk` / `Invoke-Tk` (find and press a control; `-Double`,
  `-Right` for real clicks), `Get-TkControls` (what can be pressed now),
  `Get-TkHealth`, `Send-TkMouse` (clicks as window messages), `Save-TkShot`.
- `soak.ps1 -Minutes 120`: music with every visualization and back, videos
  with seeks and pauses, the end of a file, picture in picture and the mini
  window, in a loop; a CSV of the health all along and a summary with the
  trends per hour.
- `leak.ps1`: each action repeated, memory and handles per round.
- `leak-compare.ps1`: the same loop in two builds, or with another video
  output (`-Vout gl`), to tell our leaks from VLC's.
- `unc-hang.ps1`: opens a media on `\\10.255.255.1`, which never answers,
  and counts the seconds the window does not respond (anything the
  interface thread does with that path shows up).
- `crashhunt.ps1`: starts, plays, idles past the 30 s after which Qt's pool
  threads end, quits, in a loop; crashes leave minidumps in
  `%LOCALAPPDATA%\terrikon\crashes`.
- `d3dleak.cpp`: creates and releases a D3D11 device in a loop (the driver
  alone does not leak).

The clip export is tested inside the player: `TERRIKON_SELFTEST=<config.json>`
makes it export the clips listed there and write `<config>.result.json`, with
the size shown beforehand next to the size made.

## Driving the interface (automation)

Started with `TERRIKON_AUTOMATION=<port>` and a random hex
`TERRIKON_AUTOMATION_TOKEN` in the environment (Start-Tk generates one and uses
4213), Terrikon listens on 127.0.0.1 for one command per line and answers
one line of JSON: `items`, `at X Y`, `hover`, `click`, `wheel`, `key`, `type`,
`get`/`set`/`props`, `eval`, `grab`, `player`, `widgets`, `windows`; `help`
lists them. `Send-TkUi` in tk.psm1 sends them. Pointer, clicks and keys go to
Qt itself, so hovering works without taking the desktop's mouse.

## Continue Watching (Linux)

Run `test/terrikon/check_continue_watching.sh /path/to/meson-build` with Qt,
medialibrary, the external preparser, FFmpeg, and the Qt development packages
available. The smoke test uses a disposable profile with a synthetic video.
It checks Cancel, Save, persistence across fresh processes, both list and
grid layouts, and preservation of the saved playback position.

## Media library shutdown (Linux)

Build Terrikon with the medialibrary plugin linked to shared medialibrary
0.15. Run `sh test/terrikon/check_medialibrary_shutdown.sh /path/to/build`
against the Meson or Autotools build tree. For a library outside the system
search path, put its directory on `LD_LIBRARY_PATH`.

The test opens the same database five times and checks playback progress,
tries a locked database, and closes overlapping core instances. Each case
runs in a separate process and reports success after shared library
finalization. The busy case also requires the lock refusal in the
medialibrary log, so an unloadable plugin cannot pass that case.
To compare plugins against the same core, set `VLC_PLUGIN_PATH` to a
complete plugin directory for each run. Pass `reopen`, `busy` or `overlap`
after the build path to run a single case.

## Mini progress (Linux)

With a disposable automation-enabled player running, play a local audio track
and return to a library page. Move the pointer away from the mini seek bar,
then run `python3 test/terrikon/check_mini_progress.py --port PORT` with the
same automation token. The check exercises the live mini slider and confirms
that nearby passive playback positions share one pixel and the two endpoints
remain exact.

## Music economy mode (Linux)

Play a local audio track with artwork in an automation-enabled, disposable
profile. Run `python3 test/terrikon/check_music_economy.py --port PORT
--software` under Qt Quick Software or llvmpipe, or use `--accelerated` on
a hardware renderer. The check opens the music view and toggles the
manual override; the music artwork blur must follow the effective mode.

## Performance benchmark (Linux)

[Run the Terrikon benchmark](perf/README.md) to generate synthetic media,
measure eight player scenarios under Xvfb, and compare results across builds.

## Clip export (Linux)

Run `bash test/terrikon/check_clip_copy.sh /path/to/build` with the Qt and
libavformat development packages used by the build, and FFmpeg with libx264.
The script links the built ClipExporter and checks both the explicit keyframe
mode and frame-accurate Original mode. It generates its own video, audio and
subtitle tracks and checks frame times, decoded pixels, copied packet hashes
and cancellation.

For a container build where FFmpeg runs on the host, pass
`--compile-only /shared/test-dir` in the container. Run the same script on the
host with `--run-only /shared/test-dir` and Qt's libraries on
`LD_LIBRARY_PATH`. Use a fresh test directory for each run.

## Compatibility notice

Run `python3 test/terrikon/check_compatibility_notice.py` with PySide6 installed.
The test draws the production QML strip with Qt Quick Software. It checks
batching, settings-only rules, frame acknowledgement, the timeout, Close
and Details, and a late rule while Preferences is open. It also checks
focus, stale callbacks, and hide/restore. The native layout uses a stand-in
for the video HWND; verify it separately on Windows 7 without composition.
Pass a PNG filename to save the rendered notice.

## Player controls accessibility

Run `python3 test/terrikon/check_player_accessibility.py` with PySide6.
The Qt Quick Software fixture uses the real visualization chip, PiP overlay
and mini visualizer controls with synthetic player state. It checks Tab and
Backtab, visible focus, keyboard and pointer activation, accessible names,
roles and checked state. Check the actual screen reader and video window
separately on Windows.
