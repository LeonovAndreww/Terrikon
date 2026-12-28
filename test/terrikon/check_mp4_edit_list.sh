#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Native build with MP4, libavcodec, vmem, amem, and libvlc.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
build=$(CDPATH= cd -- "${1:?Pass the Meson build directory}" && pwd)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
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
    "$repo/test/terrikon/mp4_edit_list.c" -L"$build/lib" -L"$build/src" -lvlc -lvlccore \
    -o "$scratch/test"
export LD_LIBRARY_PATH="$build/lib:$build/src${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export VLC_PLUGIN_PATH="${VLC_PLUGIN_PATH:-$build/modules}"
for variant in b2 b0 signed; do
    case "$variant" in
        b2) b=2; set -- ;;
        b0) b=0; set -- ;;
        signed) b=2; set -- -movflags negative_cts_offsets ;;
    esac
    ffmpeg -v error -f rawvideo -pix_fmt yuv420p -s 320x180 -r 30 -i "$scratch/markers.yuv" \
        -i "$scratch/click.wav" -c:v libx264 -preset ultrafast -g 60 -bf "$b" \
        -threads 2 -c:a aac "$@" "$scratch/base.mp4"
    python3 "$repo/test/terrikon/mp4_edit_list_fixture.py" "$scratch/base.mp4" "$scratch/$variant"
    rm "$scratch/base.mp4"
    for fixture in gap skip repeat leading; do
        echo "$variant $fixture"
        timeout 25 "$scratch/test" "$scratch/$variant-$fixture.mp4" "$fixture"
    done
    timeout 25 "$scratch/test" "$scratch/$variant-gap.mp4" seek
done
