#!/bin/sh
# Use a temporary profile and actual Widgets + software Qt Quick input.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
src=${JOURNAL_REPO:-$repo}
: "${VLC_BUILD:?set VLC_BUILD to a local Meson core build directory}"
qt="$src/modules/gui/qt"
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
trap 'exit 130' HUP INT TERM
if [ "$src" = "$repo" ]; then
    legacy=
    handler="$qt/util/vlcqtmessagehandler.cpp"
else
    legacy=-DLEGACY_JOURNAL
    handler="$qt/util/vlctick.cpp"
fi
${MOC:-moc} "$qt/terrikon/diagnostics.hpp" -o "$scratch/moc_diagnostics.cpp"
${CXX:-c++} -std=c++17 -fPIC -pthread -DHAVE_CONFIG_H $legacy \
    -I"$VLC_BUILD" -I"$src/include" -I"$qt" ${QT_CFLAGS:-$(pkg-config --cflags Qt6Quick Qt6Widgets Qt6Test)} \
    "$qt/terrikon/diagnostics.cpp" "$scratch/moc_diagnostics.cpp" \
    $handler "$repo/test/terrikon/diagnostics_privacy.cpp" \
    -Wl,-rpath,"$VLC_BUILD/src" -L"$VLC_BUILD/src" -lvlccore \
    ${QT_LIBS:-$(pkg-config --libs Qt6Quick Qt6Widgets Qt6Test)} -o "$scratch/check"
export XDG_DATA_HOME="$scratch/data" XDG_CONFIG_HOME="$scratch/config"
export QT_QPA_PLATFORM=${QT_QPA_PLATFORM:-offscreen} QT_QUICK_BACKEND=software
ulimit -c 0
"$scratch/check" "$XDG_DATA_HOME"
