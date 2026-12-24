#!/bin/sh
# Safe local dummy files. Linux: run on an ordinary filesystem with
# renameat2(RENAME_NOREPLACE) and hard-link support; no special mount needed.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
${CXX:-c++} -std=c++17 -fPIC -I"$repo/modules/gui/qt" \
    ${QT_CFLAGS:-$(pkg-config --cflags Qt6Core)} "$repo/test/terrikon/clip_publish.cpp" \
    ${QT_LIBS:-$(pkg-config --libs Qt6Core)} -o "$scratch/check"
"$scratch/check"
