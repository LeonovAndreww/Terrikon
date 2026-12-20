#!/usr/bin/env bash
# Logical work-area sizing and the actual QWindow settings restore (Linux Qt 6).
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
qt=$repo/modules/gui/qt
"${CXX:-c++}" -std=c++17 -fPIC -ffunction-sections -fdata-sections \
    -Drestrict=__restrict -I"$qt" -I"$repo/include" $(pkg-config --cflags Qt6Quick Qt6Widgets) \
    "$repo/test/terrikon/window_geometry.cpp" "$qt/widgets/native/qvlcframe.cpp" \
    -Wl,--gc-sections $(pkg-config --libs Qt6Quick Qt6Widgets) -o "$scratch/test"
cat > "$scratch/screens.json" <<'JSON'
{
    "windowFrameMargins": true,
    "screens": [
        {"name": "Primary", "x": 0, "y": 0, "width": 1024, "height": 728},
        {"name": "Left", "x": -1280, "y": -120, "width": 1280, "height": 964, "dpr": 1.5}
    ]
}
JSON
QT_QPA_OFFSCREEN_NO_GLX=1 "$scratch/test" -platform "offscreen:configfile=$scratch/screens.json"
