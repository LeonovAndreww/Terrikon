#!/bin/sh
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
cflags=${QT_CFLAGS:-$(pkg-config --cflags Qt6Core)}
libs=${QT_LIBS:-$(pkg-config --libs Qt6Core)}
${CXX:-c++} -std=c++17 -Wall -Wextra -Werror -fPIC $cflags \
    "$repo/test/terrikon/preview_cache_generation.cpp" $libs -o "$scratch/test"
"$scratch/test"
