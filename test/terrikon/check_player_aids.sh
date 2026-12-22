#!/bin/sh
# Use a local core with adummy and real Qt Quick items; no media or network.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
: "${VLC_BUILD:?set VLC_BUILD to a local Meson core build directory}"
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
trap 'exit 130' HUP INT TERM
export VLC_PLUGIN_PATH="$VLC_BUILD/modules"
export XDG_CONFIG_HOME="$scratch/config" XDG_DATA_HOME="$scratch/data"
export QT_QPA_PLATFORM=${QT_QPA_PLATFORM:-offscreen} QT_QUICK_BACKEND=software
ulimit -c 0
core=${VOLUME_CORE:-$VLC_BUILD}
${CC:-cc} -std=gnu11 -DHAVE_CONFIG_H -I"$core" -I"$repo/include" \
    "$repo/test/terrikon/player_aids_volume.c" -L"$core/src" -Wl,-rpath,"$core/src" -lvlccore -lm -o "$scratch/volume"
VLC_PLUGIN_PATH="$core/modules" LD_LIBRARY_PATH="$core/src${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" "$scratch/volume"
qt="$repo/modules/gui/qt"
${MOC:-moc} "$qt/terrikon/autoscroll.hpp" -o "$scratch/moc_autoscroll.cpp"
${CXX:-c++} -std=c++17 -fPIC -I"$qt" ${QT_CFLAGS:-$(pkg-config --cflags Qt6Quick Qt6Test)} \
    "$qt/terrikon/autoscroll.cpp" "$scratch/moc_autoscroll.cpp" "$repo/test/terrikon/player_aids.cpp" \
    ${QT_LIBS:-$(pkg-config --libs Qt6Quick Qt6Test)} -o "$scratch/gestures"
"$scratch/gestures" "$qt/player/qml/HoldSpeedTimer.qml"
