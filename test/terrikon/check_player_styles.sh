#!/usr/bin/env bash
# Standalone catalog tests using the same parser linked by the Qt plugin.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
c++ -std=c++17 -fPIC -Wall -Wextra -Werror $(pkg-config --cflags Qt6Gui) \
    "$repo/modules/gui/qt/terrikon/player_styles.cpp" "$repo/test/terrikon/player_styles.cpp" \
    $(pkg-config --libs Qt6Gui) -o "$scratch/test"
"$scratch/test" "$repo/modules/gui/qt/style/presets/player-styles.json"
