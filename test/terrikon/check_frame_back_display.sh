#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Linux Meson build with libvlc, ts, mkv, mp4, avcodec, vmem, wdummy, adummy.
# The default middle-resume mode exercises the long-GOP reverse and
# resume regression; middle checks stepping only. Explicit boundary and
# eof modes report the remaining diagnostic failures.
#   check_frame_back_display.sh BUILD_DIR [middle|middle-resume|boundary|eof] [audio|video] [ts|mkv|mp4]
# mp4 fails: with B frames its demuxer moves the timestamps on the first seek.
# A picture that is not displayed at times needs many runs on a loaded machine;
# check_previous_frame_display.py checks the known causes at once.
# BFRAMES=0 disables B frames; default 2.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
build=$(CDPATH= cd -- "${1:?pass the Meson build directory}" && pwd)
mode=${2:-middle-resume}
case $mode in middle|middle-resume) gop=75 ;; boundary|eof) gop=25 ;; *) exit 2 ;; esac
type=${4:-ts}
case $type in ts|mkv|mp4) ;; *) exit 2 ;; esac
case ${3:-audio} in
    audio) set -- -f lavfi -i anullsrc=r=48000:cl=stereo -c:a aac ;;
    video) set -- ;;
    *) exit 2 ;;
esac
bframes=${BFRAMES:-2}
case $bframes in 0|2) ;; *) exit 2 ;; esac
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
# Pipe synthetic frames to avoid a large intermediate raw file. Eight wide
# grey stripes encode each frame identity, robust to lossy B-frame encoding.
python3 -c 'import sys
for n in range(150):
    row = b"".join(bytes([208 if n & (1<<bit) else 32])*40 for bit in range(8))
    sys.stdout.buffer.write(row*240 + bytes([128])*(320*240//2))' |
    ffmpeg -v error -f rawvideo -pix_fmt yuv420p -s 320x240 -r 25 -i - \
      "$@" -t 6 -c:v libx264 \
      -crf 10 -g "$gop" -keyint_min "$gop" -sc_threshold 0 -bf "$bframes" -b_strategy 0 \
      "$scratch/markers.$type"
${CC:-cc} -std=gnu17 -Wall -Wextra -Werror -D_GNU_SOURCE -DHAVE_CONFIG_H \
    ${CPPFLAGS:-} -I"$build" -I"$build/include" -I"$repo/include" -I"$repo" -I"$repo/src" \
    "$repo/test/terrikon/frame_back_display.c" -L"$build/lib" -L"$build/src" \
    -lvlc -lvlccore -o "$scratch/frame_back_display"
export LD_LIBRARY_PATH="$build/lib:$build/src${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export VLC_PLUGIN_PATH="$build/modules"
timeout 90 "$scratch/frame_back_display" "$scratch/markers.$type" "$mode"
