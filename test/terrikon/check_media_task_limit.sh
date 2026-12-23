#!/bin/sh
# Check admission, worker lifetime and busy replies without accessing a disk or network.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
cflags=${QT_CFLAGS:-$(pkg-config --cflags Qt6Core Qt6Gui)}
libs=${QT_LIBS:-$(pkg-config --libs Qt6Core Qt6Gui)}
${CXX:-c++} -std=c++20 -Wall -Wextra -Werror -fPIC -pthread $cflags \
    -I"$repo/include" -I"$repo/modules/gui/qt" \
    "$repo/test/terrikon/media_task_limit.cpp" $libs -o "$scratch/test"
"$scratch/test"
