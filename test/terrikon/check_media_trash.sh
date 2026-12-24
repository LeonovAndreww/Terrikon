#!/bin/sh
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT HUP INT TERM
# Linux Qt uses this isolated trash location; no user data is involved.
export HOME="$build/home" XDG_DATA_HOME="$build/home/.local/share"
mkdir -p "$XDG_DATA_HOME"
${CXX:-c++} -fPIC -std=c++17 -Wall -Wextra -Werror \
    -I"$repo/modules/gui/qt" ${QT_CFLAGS:-$(pkg-config --cflags Qt6Core)} \
    "$repo/test/terrikon/media_trash.cpp" ${QT_LIBS:-$(pkg-config --libs Qt6Core)} \
    -o "$build/media_trash"
"$build/media_trash"
