#!/bin/sh
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
export QT_QPA_PLATFORM=offscreen
${CXX:-c++} -fPIC -std=c++17 -Wall -Wextra -Werror \
    -I"$repo/modules/gui/qt" ${QT_CFLAGS:-$(pkg-config --cflags Qt6Gui)} \
    "$repo/test/terrikon/clipboard_clips.cpp" ${QT_LIBS:-$(pkg-config --libs Qt6Gui)} \
    -o "$scratch/check"
"$scratch/check"
