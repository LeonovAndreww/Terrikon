#!/bin/sh
# Test Windows IPC playlist semantics against a local VLC core, without a GUI.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
: "${VLC_BUILD:?set VLC_BUILD to the local Meson core build directory}"
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
python3 - "$scratch" <<'PY'
import sys
import struct
from pathlib import Path
pcm = bytes(8 * 48000 * 4)
fmt = struct.pack("<HHIIHH", 3, 1, 48000, 48000 * 4, 4, 32)
wav = b"WAVEfmt " + struct.pack("<I", len(fmt)) + fmt
wav += b"data" + struct.pack("<I", len(pcm)) + pcm
wav = b"RIFF" + struct.pack("<I", len(wav)) + wav
for name in ("a.wav", "b.wav", "c.wav"):
    (Path(sys.argv[1]) / name).write_bytes(wav)
PY
${CC:-cc} -std=gnu17 -Wall -Wextra -Werror -DHAVE_CONFIG_H \
    -include "$VLC_BUILD/config.h" -I"$repo/include" \
    "$repo/test/terrikon/windows_ipc_playlist.c" \
    -Wl,-rpath,"$VLC_BUILD/src" -L"$VLC_BUILD/src" -lvlccore -o "$scratch/check"
VLC_PLUGIN_PATH="$VLC_BUILD/modules" "$scratch/check" \
    "$scratch/a.wav" "$scratch/b.wav" "$scratch/c.wav"
