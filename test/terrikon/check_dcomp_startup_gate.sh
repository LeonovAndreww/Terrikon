#!/usr/bin/env bash
# Exercise readiness timeouts independently of any Windows graphics driver.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$repo/modules/gui/qt" "$repo/test/terrikon/dcomp_startup_gate.cpp" \
    -o "$scratch/check"
timeout 5s "$scratch/check"
