# Terrikon

Terrikon is a personal fork of VLC 4 with a new interface. It is VLC's
engine, so it plays the same files and streams; the window around it is
redone: the home page, the media library, the music player, the controls.
Made for Windows first; it also builds and runs on Linux.

A terrikon is the cone-shaped spoil heap of a coal mine.

![Home](doc/screenshots/home.jpg)

![Music](doc/screenshots/music.jpg)

## Install

Windows 10 and 11, 64-bit: take `Terrikon-…-win64-setup.exe` from
[Releases](https://github.com/LeonovAndreww/Terrikon/releases/latest).
There is also a portable zip. The installed player checks for new releases
once a day and updates itself; this can be turned off in the settings.

### Upgrading an old Windows portable profile

With a `portable` directory next to `terrikon.exe`, Terrikon keeps its profile
under `portable/terrikon`, separate from VLC. Existing Terrikon interface
settings already stored there stay in place.

Close both Terrikon and VLC before opening the new portable version. If
Terrikon finds its existing interface settings and no VLC executable next to
it, it copies the old player settings at startup. Otherwise it asks you to
confirm where the settings came from. Importing an old media library always
requires confirmation: the two players used the same location in older
portable versions. Choose **Yes** only for files from your Terrikon copy.

The import leaves the original files alone and does not replace a new
configuration or library. If you already started a newer version with an
empty profile, use a separate copy of the original portable folder for the
upgrade instead of overwriting your current profile. A media library must
be closed cleanly without SQLite journal files before it can be imported.


There are no Linux packages yet; see "Building" below.

VLC 4 itself is not released yet, and Terrikon follows its development
branch, so expect rough edges.

## What is different from VLC

- Several audio tracks can play at once, each with its own volume.
- Clips: pick a part of a video, loop it, save or copy it, also as a vertical 9:16 crop.
  See [clip subtitles](doc/terrikon-clip-export.md) for format limits.
- A music player with a big cover, the queue, synced lyrics and a visualizer.
- The seek bar shows previews, audio waveforms and chapters.
- Picture in picture, in the window or in a small window of its own.
- A full Russian translation.
- More than 100 fixes of VLC 4 bugs: crashes, hangs on network drives,
  playback that stopped after a seek, and others. The list, with the cause
  of each, is in [doc/terrikon-fixes.md](doc/terrikon-fixes.md).

## Building

It builds like VLC 4; see VideoLAN's
[build guides](https://wiki.videolan.org/Category:Building/).

- Windows builds are cross-compiled on Linux in VideoLAN's Docker image
  `registry.videolan.org/vlc-debian-win64-posix`
  (`extras/package/win32/build.sh`), with static Qt 6.12.1. See the
  [release checklist](doc/terrikon-release-checklist.md) for the Windows 7
  package profile and native test gates.
- On Linux: Qt 6.8 or later and medialibrary 0.15.x, then
  `./bootstrap && ./configure --enable-qt && make`.

## License

GPL 2.0 or later, as VLC (libVLC is LGPL 2.1 or later); see [COPYING](COPYING).

Terrikon is not made or endorsed by VideoLAN. All the hard work, the engine
that plays everything, is theirs: thanks to the VideoLAN team and the VLC
contributors. VLC is at [videolan.org](https://www.videolan.org/).

Screenshots show films by the Blender Foundation (Big Buck Bunny, Sintel,
Tears of Steel, CC BY) and music by Kevin MacLeod (incompetech.com, CC BY 4.0).
