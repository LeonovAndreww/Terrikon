#!/bin/sh
# Which missing files the media library may forget. No drive is unplugged.
# For Windows: CXX=x86_64-w64-mingw32-g++ RUNNER=wine CXXFLAGS=-static
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
${CXX:-c++} -std=c++17 -Wall -Wextra -Werror ${CXXFLAGS:-} \
    "$repo/test/terrikon/gone_media.cpp" -o "$scratch/check.exe"
mkdir "$scratch/home"
cd "$scratch"
${RUNNER:-} ./check.exe home
