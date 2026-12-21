#!/bin/sh
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
moc=${MOC:-$(pkg-config --variable=libexecdir Qt6Core)/moc}
"$moc" "$repo/test/terrikon/recovery_agent.cpp" -o "$scratch/recovery_agent.moc"
${CXX:-c++} -std=c++17 -fPIC -pthread -Wall -Wextra -Werror -Drestrict=__restrict \
    -I"$repo/include" -I"$repo/modules/gui/qt" -I"$scratch" \
    ${QT_CFLAGS:-$(pkg-config --cflags Qt6Widgets)} "$repo/test/terrikon/recovery_agent.cpp" \
    ${QT_LIBS:-$(pkg-config --libs Qt6Widgets)} -o "$scratch/check"
QT_QPA_PLATFORM=${QT_QPA_PLATFORM:-offscreen} "$scratch/check"
