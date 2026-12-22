#!/bin/sh
# Load the real folder model from Qt Quick with and without an active library.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
build=${VLC_BUILD:?set VLC_BUILD to the local VLC core build directory}
fixture="$repo/test/terrikon/optional_ml_fixture"
qt="$repo/modules/gui/qt"
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
moc=${MOC:-$(pkg-config --variable=libexecdir Qt6Core)/moc}
cflags=${QT_CFLAGS:-$(pkg-config --cflags Qt6Quick Qt6Qml)}
libs=${QT_LIBS:-$(pkg-config --libs Qt6Quick Qt6Qml)}
for header in "$fixture/maininterface/mainctx.hpp" "$qt/medialibrary/mlfoldersmodel.hpp"; do
    "$moc" -I"$fixture" -I"$repo/include" $cflags "$header" -o "$scratch/moc_$(basename "$header").cpp"
done
${CXX:-c++} -std=c++17 -fPIC -include "$build/config.h" \
    -I"$fixture" -I"$repo/include" -I"$qt" $cflags \
    "$repo/test/terrikon/optional_ml.cpp" "$qt/medialibrary/mlfoldersmodel.cpp" \
    "$scratch/"*.cpp $libs -L"$build/src" -Wl,-rpath,"$build/src" -lvlccore -o "$scratch/test"
QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software "$scratch/test"
