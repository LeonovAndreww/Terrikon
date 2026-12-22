#!/bin/sh
# Run against a local VLC core build containing the playlist demuxer.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
: "${VLC_BUILD:?set VLC_BUILD to the local Meson core build directory}"
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
qt="$repo/modules/gui/qt"
${CXX:-c++} -std=c++17 -fPIC -pthread -Wall -Wextra -Werror -DHAVE_CONFIG_H \
    -I"$VLC_BUILD" -I"$repo/include" -I"$qt" ${QT_CFLAGS:-$(pkg-config --cflags Qt6Core)} \
    "$qt/playlist/network_prefetch.cpp" "$qt/playlist/queue_snapshot.cpp" "$repo/test/terrikon/queue_snapshot.cpp" \
    -Wl,-rpath,"$VLC_BUILD/src" -L"$VLC_BUILD/src" -lvlccore \
    ${QT_LIBS:-$(pkg-config --libs Qt6Core)} -o "$scratch/check"
VLC_PLUGIN_PATH="$VLC_BUILD/modules" "$scratch/check"
