#!/bin/sh
# Requires a local VLC core with rawvid, rawvideo, wdummy and vmem,
# plus Qt Quick's software renderer.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
: "${VLC_BUILD:?set VLC_BUILD to a local VLC build directory}"
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
export XDG_CONFIG_HOME="$scratch/config" XDG_DATA_HOME="$scratch/data"
export QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software
export VLC_PLUGIN_PATH="$VLC_BUILD/modules"
qt="$repo/modules/gui/qt"
${PYTHON:-python3} - "$scratch" <<'PY'
from pathlib import Path
import sys

for name, pixel in (("red", (0, 0, 255, 255)), ("blue", (255, 0, 0, 255))):
    w, h = 160, 90
    frame = bytes(pixel) * (w * h)
    (Path(sys.argv[1]) / (name + ".y4m")).write_bytes(
        b"YUV4MPEG2 W160 H90 F25:1 Ip A1:1 C420\n" + (b"FRAME\n" + frame) * 50)
PY
cflags=${QT_CFLAGS:-$(pkg-config --cflags Qt6Quick Qt6Widgets)}
libs=${QT_LIBS:-$(pkg-config --libs Qt6Quick Qt6Widgets)}
${MOC:-moc} -I"$qt" -I"$repo/include" $cflags "$qt/terrikon/video_preview.hpp" -o "$scratch/moc.cpp"
${CXX:-c++} -std=c++20 -fPIC -DHAVE_CONFIG_H -I"$VLC_BUILD" -I"$repo/include" -I"$qt" $cflags \
    "$repo/test/terrikon/video_preview.cpp" "$qt/terrikon/video_preview.cpp" "$scratch/moc.cpp" \
    $libs -L"$VLC_BUILD/src" -L"$VLC_BUILD/lib" -lvlccore -lvlc \
    -Wl,-rpath,"$VLC_BUILD/src" -Wl,-rpath,"$VLC_BUILD/lib" -o "$scratch/test"
ulimit -c 0
"$scratch/test" "$scratch/red.y4m" "$scratch/blue.y4m"
