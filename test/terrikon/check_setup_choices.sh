#!/bin/sh
# How the player reads the choices made in the Windows setup
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
${CXX:-c++} -std=c++17 -fPIC -Wall -Wextra -I"$repo/modules/gui/qt" \
    ${QT_CFLAGS:-$(pkg-config --cflags Qt6Core)} "$repo/test/terrikon/setup_choices.cpp" \
    ${QT_LIBS:-$(pkg-config --libs Qt6Core)} -o "$tmp/check.exe"
case $(${CXX:-c++} -dumpmachine) in
    *mingw*) # also reads the registry, of a throwaway Wine prefix
        export WINEPREFIX="$tmp/prefix"
        wine "$tmp/check.exe" registry
        wineserver -k || : ;;
    *) "$tmp/check.exe" ;;
esac
echo 'Setup choices passed'
