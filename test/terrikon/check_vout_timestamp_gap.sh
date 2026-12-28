#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Headless Linux Meson build: MP4, avcodec, vmem, wdummy, amem.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
build=$(CDPATH= cd -- "${1:?pass the Meson build directory}" && pwd)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
export LD_LIBRARY_PATH="$build/lib:$build/src${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export VLC_PLUGIN_PATH="$build/modules"
${CC:-cc} -std=gnu17 -Wall -Wextra -Werror ${CPPFLAGS:-} \
    -I"$build/include" -I"$repo/include" "$repo/test/terrikon/vout_timestamp_gap.c" \
    -L"$build/lib" -lvlc -o "$scratch/gap"
markers() {
    python3 -c 'import sys
for n in range(150):
    row = b"".join(bytes([208 if n & (1<<bit) else 32])*40 for bit in range(8))
    sys.stdout.buffer.write(row*180 + bytes([128])*(320*180//2))'
}
for bframes in 0 2; do
    markers |
        ffmpeg -v error -f rawvideo -pix_fmt yuv420p -s 320x180 -r 30 -i - \
          -f lavfi -i anullsrc=r=48000:cl=mono -t 5 \
          -vf "select=not(between(n\,60\,89))" -fps_mode vfr \
          -c:v libx264 -crf 10 -g 60 -bf "$bframes" -c:a aac \
          "$scratch/gap-$bframes.mp4"
    for mode in play pause step seek stop; do
        timeout 20 "$scratch/gap" "$scratch/gap-$bframes.mp4" "$mode"
    done
done

timeout 20 "$scratch/gap" "$scratch/gap-2.mp4" play --clock-master=monotonic
timeout 20 "$scratch/gap" "$scratch/gap-2.mp4" play --video-filter=adjust
timeout 20 "$scratch/gap" "$scratch/gap-2.mp4" fps '--video-filter=fps{fps=30}'
# Yadif needs one future input to output the previous frame.
markers |
    ffmpeg -v error -f rawvideo -pix_fmt yuv420p -s 320x180 -r 30 -i - \
      -f lavfi -i anullsrc=r=48000:cl=mono -t 5 \
      -vf "select=not(between(n\,60\,89))" -fps_mode vfr \
      -c:v libx264 -crf 10 -g 60 -bf 2 -flags +ilme+ildct \
      -x264-params tff=1 -c:a aac "$scratch/interlaced.mp4"
timeout 20 "$scratch/gap" "$scratch/interlaced.mp4" yadif
timeout 20 "$scratch/gap" "$scratch/gap-2.mp4" fast --clock-master=monotonic
timeout 20 "$scratch/gap" "$scratch/gap-2.mp4" slow --clock-master=monotonic

# A video-only gap shorter than the input PCR discontinuity threshold (300ms).
# A longer PCR discontinuity is a separate clock-context problem, not a
# premature presentation against an otherwise correct system timestamp.
markers |
    ffmpeg -v error -f rawvideo -pix_fmt yuv420p -s 320x180 -r 30 -i - \
      -vf "select=not(between(n\,60\,65))" -fps_mode vfr \
      -c:v libx264 -crf 10 -g 60 -bf 2 "$scratch/short.mp4"
timeout 20 "$scratch/gap" "$scratch/short.mp4" short

# Keep audio contiguous through a longer picture gap and through the last
# picture; an empty decoder queue must not signal EOF while a frame is due.
# Buffer enough for the long gap to isolate the vout from input-clock
# reanchoring, which is a separate problem.
markers |
    ffmpeg -v error -f rawvideo -pix_fmt yuv420p -s 320x180 -r 30 -i - \
      -f lavfi -i anullsrc=r=48000:cl=mono -t 8 \
      -vf "select=not(between(n\,60\,89)),setpts=PTS+3/TB*gte(PTS\,3/TB)" \
      -fps_mode vfr -c:v libx264 -crf 10 -g 60 -bf 2 -c:a aac "$scratch/long.mp4"
timeout 20 "$scratch/gap" "$scratch/long.mp4" long --file-caching=5000
timeout 20 "$scratch/gap" "$scratch/long.mp4" stop --file-caching=5000
markers |
    ffmpeg -v error -f rawvideo -pix_fmt yuv420p -s 320x180 -r 30 -i - \
      -f lavfi -i anullsrc=r=48000:cl=mono -t 3.05 \
      -vf "select=lt(n\,60)+eq(n\,90)" -fps_mode vfr \
      -c:v libx264 -crf 10 -g 60 -bf 2 -c:a aac "$scratch/tail.mp4"
timeout 20 "$scratch/gap" "$scratch/tail.mp4" tail
markers |
    ffmpeg -v error -f rawvideo -pix_fmt yuv420p -s 320x180 -r 30 -i - \
      -vf "setpts=PTS+3600/TB*gte(N\,60)" -fps_mode vfr \
      -c:v libx264 -crf 10 -g 60 -bf 2 "$scratch/bogus.mp4"
timeout 20 "$scratch/gap" "$scratch/bogus.mp4" corrupt
