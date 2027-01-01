#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Native Linux build with MP4, H.264, adummy, vmem and libvlc.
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
python3 - "$scratch/markers.yuv" <<'PY'
import sys
with open(sys.argv[1], "wb") as out:
    for n in range(240):
        row = b"".join(bytes([208 if n & (1 << bit) else 32]) * 40
                       for bit in range(8))
        out.write(row * 180 + bytes([128]) * (320 * 180 // 2))
PY
${CC:-cc} -std=gnu17 -Wall -Wextra -Werror -I"$repo/include" -I"$build/include" \
    "$repo/test/terrikon/fragmented_mp4_seek.c" -L"$libvlc_dir" -L"$libcore_dir" \
    -lvlc -lvlccore -o "$scratch/seek"
export LD_LIBRARY_PATH="$libvlc_dir:$libcore_dir${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export VLC_PLUGIN_PATH="${VLC_PLUGIN_PATH:-$build/modules}"

encode()
{
    name=$1; shift
    ffmpeg -v error -f rawvideo -pix_fmt yuv420p -s 320x180 -r 30 \
        -i "$scratch/markers.yuv" -f lavfi -i anullsrc=r=48000:cl=stereo \
        -t 8 -vf fps=60 -c:v libx264 -preset ultrafast -g 120 -bf 2 \
        -threads 2 -c:a aac "$@" "$scratch/$name.mp4"
}
frag=frag_keyframe+empty_moov+default_base_moof
encode obs -movflags "$frag"
encode split -movflags "$frag" -frag_duration 500000
encode sidx -movflags "$frag+global_sidx" -frag_duration 500000
encode signed -movflags "$frag+negative_cts_offsets"
encode audiofirst -movflags "$frag" -map 1:a -map 0:v
encode no_b -movflags "$frag" -bf 0
encode multiple -movflags empty_moov+default_base_moof -frag_duration 4000000
encode ordinary

for fixture in obs split sidx signed audiofirst no_b multiple ordinary; do
    echo "$fixture"
    timeout 45 "$scratch/seek" "$scratch/$fixture.mp4" accurate
done
for fixture in obs split sidx multiple; do
    echo "$fixture fast"
    timeout 45 "$scratch/seek" "$scratch/$fixture.mp4" fast
done
