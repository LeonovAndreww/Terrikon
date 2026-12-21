#!/bin/sh
set -eu

# VLC must have been built with adjust, invert and sepia.
# No decoder, GPU converter or Qt VLC UI is needed.
build=$(cd "${1:?provide the VLC build directory}" && pwd)
root=$(cd "$(dirname "$0")/../.." && pwd)
qt="$root/modules/gui/qt"
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT HUP INT TERM

# Override MOC/QT_CFLAGS/QT_LIBS for an extracted SDK.
: "${MOC:=$(pkg-config --variable=libexecdir Qt6Core)/moc}"
: "${QT_CFLAGS:=$(pkg-config --cflags Qt6Quick Qt6Test)}"
: "${QT_LIBS:=$(pkg-config --libs Qt6Quick Qt6Test)}"
: "${CXX:=c++}"
"$MOC" "$qt/terrikon/settings_preview.hpp" -o "$out/preview_moc.cpp"
# Intentional splitting: SDK flags contain separate compiler arguments.
# shellcheck disable=SC2086
"$CXX" -std=c++17 -fPIC -DQT_GUI_LIB -DHAVE_CONFIG_H -I"$build" $QT_CFLAGS -I"$root/include" -I"$build/include" -I"$qt" \
    "$root/test/terrikon/settings_preview.cpp" "$qt/terrikon/settings_preview.cpp" \
    "$out/preview_moc.cpp" -L"$build/src" -lvlccore $QT_LIBS -o "$out/check"
export QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software
export LD_LIBRARY_PATH="$build/src:${LD_LIBRARY_PATH:-}"
VLC_PLUGIN_PATH="$build/modules" "$out/check"

# A build without a named filter must report unavailable, not fabricate a
# matching before/after. Retain the other real plugins.
mkdir "$out/no-adjust"
for plugin in "$build"/modules/lib*_plugin.so; do
    [ "$(basename "$plugin")" = libadjust_plugin.so ] || ln -s "$plugin" "$out/no-adjust/"
done
VLC_PLUGIN_PATH="$out/no-adjust" "$out/check" --missing-adjust
