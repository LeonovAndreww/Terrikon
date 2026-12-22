#!/bin/sh
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT HUP INT TERM
# The standalone tests use VLC headers without the generated config.h.
for test in folder_identity media_folder_patterns; do
    ${CXX:-c++} -fPIC -std=c++17 -pthread -Wall -Wextra -Werror -Drestrict=__restrict__ \
        -I"$repo/include" -I"$repo/modules/gui/qt" ${QT_CFLAGS:-$(pkg-config --cflags Qt6Core)} \
        "$repo/test/terrikon/$test.cpp" ${QT_LIBS:-$(pkg-config --libs Qt6Core)} \
        -o "$build/$test"
    "$build/$test"
done
