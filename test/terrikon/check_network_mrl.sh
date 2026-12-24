#!/bin/sh
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
src=${VALIDATOR_REPO:-$repo}
headers=${VLC_SOURCE:-$src}
: "${VLC_BUILD:?set VLC_BUILD to the local core build directory}"
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
qt="$repo/modules/gui/qt"
validator="$src/modules/gui/qt/util"
${MOC:-moc} "$validator/validators.hpp" -o "$scratch/moc.cpp"
${CXX:-c++} -std=c++17 -fPIC -Wall -Wextra -Werror -DHAVE_CONFIG_H \
    -I"$VLC_BUILD" -I"$headers/include" -I"$qt" -I"$headers/modules/gui/qt" \
    ${QT_CFLAGS:-$(pkg-config --cflags Qt6Widgets)} \
    "$validator/validators.cpp" "$repo/test/terrikon/network_mrl.cpp" "$scratch/moc.cpp" \
    -Wl,-rpath,"$VLC_BUILD/src" -L"$VLC_BUILD/src" -lvlccore \
    ${QT_LIBS:-$(pkg-config --libs Qt6Widgets)} -o "$scratch/check"
"$scratch/check"
${CXX:-c++} -std=c++17 -fPIC -pthread -Wall -Wextra -Werror -DHAVE_CONFIG_H \
    -I"$VLC_BUILD" -I"$headers/include" -I"$qt" -I"$headers/modules/gui/qt" \
    ${QT_CFLAGS:-$(pkg-config --cflags Qt6Core)} \
    "$src/modules/gui/qt/playlist/queue_snapshot.cpp" "$repo/test/terrikon/network_mrl_queue.cpp" \
    -Wl,-rpath,"$VLC_BUILD/src" -L"$VLC_BUILD/src" -lvlccore \
    ${QT_LIBS:-$(pkg-config --libs Qt6Core)} -o "$scratch/queue"
VLC_PLUGIN_PATH="$VLC_BUILD/modules" "$scratch/queue"
