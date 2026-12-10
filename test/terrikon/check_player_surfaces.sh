#!/usr/bin/env bash
# Render the production QML surfaces against deterministic bright and dark frames.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
output=${1:?Pass an output directory for the PNGs}
mkdir -p "$output"
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
c++ -std=c++17 -fPIC -Wall -Wextra -Werror $(pkg-config --cflags Qt6Quick) \
    "$repo/modules/gui/qt/terrikon/player_styles.cpp" \
    "$repo/test/terrikon/player_surfaces.cpp" $(pkg-config --libs Qt6Quick) -o "$scratch/test"
QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software \
    XDG_CACHE_HOME="$scratch/cache" "$scratch/test" "$repo/test/terrikon/player_surfaces.qml" "$output"
