#!/bin/sh
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT HUP INT TERM
${CXX:-c++} -fPIC -std=c++17 -pthread -Wall -Wextra -Werror \
    -I"$repo/include" $(pkg-config --cflags Qt6Core) \
    "$repo/test/terrikon/folder_identity.cpp" $(pkg-config --libs Qt6Core) \
    -o "$build/folder_identity"
"$build/folder_identity"
