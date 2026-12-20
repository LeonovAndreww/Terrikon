#!/usr/bin/env bash
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
"${CXX:-c++}" -std=c++17 -fPIC -Wall -Wextra -Werror \
    -I"$repo/include" -I"$repo/modules/gui/qt" $(pkg-config --cflags Qt6Core) \
    "$repo/test/terrikon/compatibility_registry.cpp" \
    $(pkg-config --libs Qt6Core) -o "$scratch/test"
"$scratch/test"
