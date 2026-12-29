#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Native Linux build: MP4, avcodec, vmem, amem and libvlc.
# Requires FFmpeg with libx264 and libx265, Python 3.
set -eu
export LC_ALL=C
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
build=$(CDPATH= cd -- "${1:?Pass the Meson build directory}" && pwd)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
export LD_LIBRARY_PATH="$build/lib:$build/src${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export VLC_PLUGIN_PATH="$build/modules"
${CC:-cc} -std=gnu17 -Wall -Wextra -Werror -I"$repo/include" -I"$build/include" \
    "$repo/test/terrikon/mp4_edit_list.c" -L"$build/lib" -L"$build/src" \
    -lvlc -lvlccore -o "$scratch/test"

# Keep motion and texture in the picture; markers identify frames. Verify
# all decoded YUV bytes against normal playback, not just the markers.
ffmpeg -v error -f lavfi -i "testsrc2=size=320x180:rate=30:duration=8" \
    -pix_fmt yuv420p -f rawvideo "$scratch/raw.yuv"
python3 - "$scratch" <<'PY'
import math
import struct
import sys
import wave
from pathlib import Path
root = Path(sys.argv[1])
with (root / "raw.yuv").open("rb") as src, (root / "markers.yuv").open("wb") as out:
    for n in range(240):
        frame = bytearray(src.read(320 * 180 * 3 // 2))
        assert len(frame) == 320 * 180 * 3 // 2
        for row in (45, 90, 135):
            for bit in range(8):
                val = 208 if n & (1 << bit) else 32
                for y in range(row - 8, row + 9):
                    x = y * 320 + bit * 40 + 10
                    frame[x:x + 21] = bytes([val]) * 21
        out.write(frame)
with wave.open(str(root / "click.wav"), "wb") as out:
    out.setparams((1, 2, 48000, 0, "NONE", "not compressed"))
    out.writeframes(b"".join(struct.pack("<h", int(15000 * math.sin(2 * math.pi * i / 48))
                                        if i % 48000 < 1920 else 0)
                            for i in range(8 * 48000)))
PY
for variant in b0 b2 signed open hevc; do
    case "$variant" in
        b0) set -- -c:v libx264 -preset medium -g 60 -bf 0 ;;
        b2) set -- -c:v libx264 -preset medium -g 60 -bf 2 ;;
        signed) set -- -c:v libx264 -preset medium -g 60 -bf 2 -movflags negative_cts_offsets ;;
        open) set -- -c:v libx264 -preset medium -g 60 -bf 3 -x264-params open-gop=1:scenecut=0 ;;
        hevc) set -- -c:v libx265 -preset medium -x265-params pools=1:frame-threads=2:keyint=60:min-keyint=60:scenecut=0:bframes=3:open-gop=1 ;;
    esac
    ffmpeg -v error -f rawvideo -pix_fmt yuv420p -s 320x180 -r 30 -i "$scratch/markers.yuv" \
        -i "$scratch/click.wav" "$@" -threads 2 -c:a aac "$scratch/base.mp4"
    python3 "$repo/test/terrikon/mp4_edit_list_fixture.py" "$scratch/base.mp4" "$scratch/$variant"
    timeout 25 "$scratch/test" "$scratch/base.mp4" hashbase >"$scratch/base.log"
    for mode in cut repeatcut firstcut leadingcut gapcut; do
        echo "$variant $mode"
        timeout 25 "$scratch/test" "$scratch/$variant-$mode.mp4" "$mode" >"$scratch/cut.log" || {
            cat "$scratch/cut.log"; exit 1;
        }
        python3 - "$scratch/base.log" "$scratch/cut.log" <<'PY'
import sys
from pathlib import Path
def frames(path):
    return [(int(line.split()[1]), line.split()[2])
            for line in Path(path).read_text().splitlines() if line.startswith("HASH ")]
base = dict(frames(sys.argv[1]))
cut = frames(sys.argv[2])
assert len(base) == 240 and len(cut) == 90
assert all(base.get(n) == h for n, h in cut), "decoded pixels differ from source"
print("PASS 90 exact pictures")
PY
    done
    timeout 25 "$scratch/test" "$scratch/$variant-cut.mp4" seekcut
    if [ "$variant" = b0 ] || [ "$variant" = b2 ]; then
        timeout 25 "$scratch/test" "$scratch/$variant-cut.mp4" stepcut
    fi
    if [ "$variant" = b2 ]; then
        mkdir "$scratch/record"
        timeout 25 "$scratch/test" "$scratch/$variant-cut.mp4" recordguard "$scratch/record"
        test -z "$(ls -A "$scratch/record")"
    fi
    rm "$scratch/base.mp4"
done
