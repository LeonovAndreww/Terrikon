#!/bin/sh
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
qt="$repo/modules/gui/qt"
${CXX:-c++} -std=c++17 -fPIC -Wall -Wextra -Werror -I"$qt" \
    ${QT_CFLAGS:-$(pkg-config --cflags Qt6Core)} "$repo/test/terrikon/recovery_snapshot.cpp" \
    ${QT_LIBS:-$(pkg-config --libs Qt6Core)} -o "$scratch/check"
"$scratch/check"
