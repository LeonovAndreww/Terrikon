#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Headless Linux build with MP4, avcodec, vmem, wdummy and amem.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
build=$(CDPATH= cd -- "${1:?pass the VLC build directory}" && pwd)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM

lib=$build/lib
core=$build/src
if [ -f "$lib/.libs/libvlc.so" ]; then
    lib=$lib/.libs
    core=$core/.libs
fi
export LD_LIBRARY_PATH="$lib:$core${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export VLC_PLUGIN_PATH="$build/modules"
${CC:-cc} -std=gnu17 -Wall -Wextra -Werror ${CPPFLAGS:-} \
    -I"$build/include" -I"$repo/include" "$repo/test/terrikon/mp4_pcr_gap.c" \
    -L"$lib" -lvlc -o "$scratch/check"

markers() {
    python3 -c 'import sys
for n in range(150):
    row = b"".join(bytes([208 if n & (1<<bit) else 32])*40 for bit in range(8))
    sys.stdout.buffer.write(row*180 + bytes([128])*(320*180//2))'
}

# Four second DTS/PTS hole in a seekable file, not a live discontinuity.
for bframes in 0 2; do
    markers | ffmpeg -v error -f rawvideo -pix_fmt yuv420p -s 320x180 -r 30 -i - \
        -vf "select=not(between(n\,60\,89)),setpts=PTS+3/TB*gte(PTS\,3/TB)" \
        -fps_mode vfr -c:v libx264 -crf 10 -g 60 -bf "$bframes" \
        "$scratch/video-$bframes.mp4"
    ffmpeg -v error -i "$scratch/video-$bframes.mp4" -c copy \
        -movflags +frag_keyframe+empty_moov+default_base_moof \
        "$scratch/frag-$bframes.mp4"
    ffmpeg -v error -i "$scratch/video-$bframes.mp4" -c copy \
        -movflags +frag_keyframe+empty_moov+default_base_moof -frag_duration 500000 \
        "$scratch/split-$bframes.mp4"
    ffmpeg -v error -i "$scratch/video-$bframes.mp4" \
        -f lavfi -i anullsrc=r=48000:cl=mono -t 8 \
        -c:v copy -c:a aac "$scratch/audio-$bframes.mp4"
    ffmpeg -v error -i "$scratch/audio-$bframes.mp4" -c copy \
        -movflags +frag_keyframe+empty_moov+default_base_moof -frag_duration 500000 \
        "$scratch/split-audio-$bframes.mp4"
    for kind in video frag split audio split-audio; do
        printf '%s B=%s\n' "$kind" "$bframes"
        timeout 20 "$scratch/check" "$scratch/$kind-$bframes.mp4" play \
            --file-caching=1000 --clock-master=monotonic
    done
done
for mode in pause seek stop; do
    timeout 20 "$scratch/check" "$scratch/video-0.mp4" "$mode" \
        --file-caching=1000 --clock-master=auto
done
# Huge timestamps must not trap the input thread in an uninterruptible wait.
markers | ffmpeg -v error -f rawvideo -pix_fmt yuv420p -s 320x180 -r 30 -i - \
    -vf "setpts=PTS+3600/TB*gte(N\,60)" -fps_mode vfr \
    -c:v libx264 -crf 10 -g 60 -bf 0 "$scratch/corrupt.mp4"
timeout 15 "$scratch/check" "$scratch/corrupt.mp4" stop \
    --file-caching=1000 --clock-master=monotonic
