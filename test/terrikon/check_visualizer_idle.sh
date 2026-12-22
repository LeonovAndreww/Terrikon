#!/bin/sh
# Exercise actual QQuickWindow paints and both active and idle timer paths.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
src=${VISUALIZER_REPO:-$repo}
: "${VLC_BUILD:?set VLC_BUILD to a local Meson core build directory}"
qt="$src/modules/gui/qt"
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
trap 'exit 130' HUP INT TERM
if [ -z "${QT_CFLAGS:-}" ]; then
    headers=$(pkg-config --variable=includedir Qt6Gui)
    version=$(pkg-config --modversion Qt6Gui)
    QT_CFLAGS="$(pkg-config --cflags Qt6Quick Qt6Widgets Qt6Test) -I$headers/QtGui/$version/QtGui"
fi
legacy=
if [ "$src" != "$repo" ]; then legacy=-DLEGACY_VISUALIZER; fi
${MOC:-moc} "$qt/terrikon/audio_visualizer.hpp" -o "$scratch/moc_audio_visualizer.cpp"
${CXX:-c++} -std=c++17 -fPIC -DHAVE_CONFIG_H $legacy -ffunction-sections -fdata-sections \
    -I"$VLC_BUILD" -I"$src/include" -I"$qt" $QT_CFLAGS \
    "$qt/terrikon/audio_visualizer.cpp" "$scratch/moc_audio_visualizer.cpp" "$repo/test/terrikon/visualizer_idle.cpp" \
    -Wl,--gc-sections,-rpath,"$VLC_BUILD/src" -L"$VLC_BUILD/src" -lvlccore \
    ${QT_LIBS:-$(pkg-config --libs Qt6Quick Qt6Widgets Qt6Test)} -o "$scratch/check"
export QT_QPA_PLATFORM=${QT_QPA_PLATFORM:-offscreen} QT_QUICK_BACKEND=software
ulimit -c 0
"$scratch/check"
