#!/bin/sh
# Linux fixture using the actual launcher mode from a completed core build.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
: "${VLC_BUILD:?set VLC_BUILD}"
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
${CXX:-c++} -std=c++17 -fPIC -Wall -Wextra -Werror -I"$repo/modules/gui/qt" \
    ${QT_CFLAGS:-$(pkg-config --cflags Qt6Core)} "$repo/test/terrikon/media_helper_process.cpp" \
    ${QT_LIBS:-$(pkg-config --libs Qt6Core)} -o "$scratch/check"
export LD_LIBRARY_PATH="$VLC_BUILD/src:$VLC_BUILD/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
"$scratch/check" "$VLC_BUILD/bin/terrikon"
