#!/bin/sh
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
qt="$repo/modules/gui/qt"
${CXX:-c++} -std=c++17 -fPIC -Wall -Wextra -Werror -I"$qt" \
    ${QT_CFLAGS:-$(pkg-config --cflags Qt6Widgets)} "$qt/terrikon/window_theme.cpp" \
    "$repo/test/terrikon/window_theme.cpp" ${QT_LIBS:-$(pkg-config --libs Qt6Widgets)} \
    -o "$scratch/check"
QT_QPA_PLATFORM=${QT_QPA_PLATFORM:-offscreen} "$scratch/check" "$qt/pixmaps/prefs/spref_video.svg"
