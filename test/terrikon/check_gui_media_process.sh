#!/bin/sh
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
${CXX:-c++} -fPIC -std=c++17 -Wall -Wextra -Werror \
    -I"$repo/modules/gui/qt" ${QT_CFLAGS:-$(pkg-config --cflags Qt6Core)} \
    "$repo/test/terrikon/gui_media_process.cpp" ${QT_LIBS:-$(pkg-config --libs Qt6Core)} \
    -o "$scratch/check"
"$scratch/check" "$@"
