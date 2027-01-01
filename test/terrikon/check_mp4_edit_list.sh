#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Run against a native build with MP4, libavcodec, vmem, amem, and libvlc.
# An optional new output directory keeps the fixtures for GUI testing.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
build=$(CDPATH= cd -- "${1:?Pass the VLC build directory}" && pwd)
libvlc_dir="$build/lib"
libcore_dir="$build/src"
if [ -f "$build/config.status" ]; then
    libvlc_dir="$libvlc_dir/.libs"
    libcore_dir="$libcore_dir/.libs"
fi
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
fixtures=$scratch
if [ "$#" -ge 2 ]; then
    mkdir -- "$2"
    fixtures=$(CDPATH= cd -- "$2" && pwd)
fi
python3 - "$scratch" <<'PY'
import math
import struct
import sys
import wave
from pathlib import Path
root = Path(sys.argv[1])
with (root / "markers.yuv").open("wb") as out:
    for n in range(240):
        row = b"".join(bytes([208 if n & (1 << b) else 32]) * 40 for b in range(8))
        out.write(row * 180 + bytes([128]) * (320 * 180 // 2))
with wave.open(str(root / "click.wav"), "wb") as out:
    out.setparams((1, 2, 48000, 0, "NONE", "not compressed"))
    out.writeframes(b"".join(struct.pack("<h", int(15000 * math.sin(2 * math.pi * i / 48))
                                        if i % 48000 < 1920 else 0)
                            for i in range(8 * 48000)))
PY
${CC:-cc} -std=gnu17 -Wall -Wextra -Werror -I"$repo/include" -I"$build/include" \
    "$repo/test/terrikon/mp4_edit_list.c" -L"$libvlc_dir" -L"$libcore_dir" -lvlc -lvlccore \
    -o "$scratch/test"
export LD_LIBRARY_PATH="$libvlc_dir:$libcore_dir${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export VLC_PLUGIN_PATH="${VLC_PLUGIN_PATH:-$build/modules}"
for variant in b2 b0 signed; do
    case "$variant" in
        b2) b=2; set -- ;;
        b0) b=0; set -- ;;
        signed) b=2; set -- -movflags negative_cts_offsets ;;
    esac
    ffmpeg -v error -f rawvideo -pix_fmt yuv420p -s 320x180 -r 30 -i "$scratch/markers.yuv" \
        -i "$scratch/click.wav" -c:v libx264 -preset ultrafast -g 60 -bf "$b" \
        -threads 2 -c:a aac "$@" "$fixtures/$variant-base.mp4"
    python3 "$repo/test/terrikon/mp4_edit_list_fixture.py" \
        "$fixtures/$variant-base.mp4" "$fixtures/$variant"
    for fixture in gap skip reorder repeat leading; do
        echo "$variant $fixture"
        timeout 25 "$scratch/test" "$fixtures/$variant-$fixture.mp4" "$fixture"
    done
    timeout 25 "$scratch/test" "$fixtures/$variant-gap.mp4" seek
    timeout 25 "$scratch/test" "$fixtures/$variant-gap.mp4" seek-end
done
