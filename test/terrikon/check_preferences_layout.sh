#!/usr/bin/env bash
# Exercise the generated Interface form with native Qt Widgets styles.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
qt=$repo/modules/gui/qt
uic=${UIC:-$(pkg-config --variable=libexecdir Qt6Core)/uic}
"$uic" "$qt/dialogs/preferences/sprefs_interface.ui" -o "$scratch/ui_sprefs_interface.h"
"${CXX:-c++}" -std=c++17 -fPIC -I"$qt" -I"$scratch" \
    ${QT_CFLAGS:-$(pkg-config --cflags Qt6Widgets Qt6Test)} \
    "$repo/test/terrikon/preferences_layout.cpp" \
    ${QT_LIBS:-$(pkg-config --libs Qt6Widgets Qt6Test)} -o "$scratch/test"
cat > "$scratch/screens.json" <<'JSON'
{
    "windowFrameMargins": true,
    "screens": [
        {"name": "Primary", "x": 0, "y": 0, "width": 1024, "height": 728},
        {"name": "Left", "x": -800, "y": -140, "width": 800, "height": 650, "dpr": 1.5}
    ]
}
JSON
QT_QPA_OFFSCREEN_NO_GLX=1 QT_QUICK_BACKEND=software "$scratch/test" \
    -platform "offscreen:configfile=$scratch/screens.json" "$qt/pixmaps/prefs"
