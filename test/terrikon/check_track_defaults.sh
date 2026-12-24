#!/bin/sh
# Run the actual Qt track model against an isolated, deterministic VLC API fixture.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
src=${TRACKS_REPO:-$repo}
qt="$src/modules/gui/qt"
build=${VLC_BUILD:?Set VLC_BUILD to the absolute path of a built VLC tree}
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
moc=${MOC:-$(pkg-config --variable=libexecdir Qt6Core)/moc}
cflags=${QT_CFLAGS:-$(pkg-config --cflags Qt6Qml Qt6Widgets)}
libs=${QT_LIBS:-$(pkg-config --libs Qt6Qml Qt6Widgets)}

for header in player/input_models util/vlctick; do
    "$moc" $cflags -DHAVE_CONFIG_H -I"$build" -I"$src/include" -I"$qt" \
        "$qt/$header.hpp" -o "$scratch/$(basename "$header").moc.cpp"
done
${CXX:-c++} -std=c++20 -fPIC -DHAVE_CONFIG_H $cflags -I"$build" -I"$src/include" -I"$qt" \
    "$repo/test/terrikon/track_defaults.cpp" "$qt/player/input_models.cpp" "$qt/util/vlctick.cpp" \
    "$scratch/input_models.moc.cpp" "$scratch/vlctick.moc.cpp" \
    $libs -L"$build/src" -lvlccore -Wl,-rpath,"$build/src" -o "$scratch/test"
"$scratch/test" "$@"
