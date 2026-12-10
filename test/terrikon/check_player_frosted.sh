#!/usr/bin/env bash
# A displayless Vulkan check of the production shader and QML surface.
# Needs Qt 6.6+ private QtGui headers and a working Vulkan driver (e.g. lavapipe).
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
output=${1:?Pass an output directory for the PNGs}
mkdir -p "$output"
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
qsb -o "$scratch/PlayerFrost.frag.qsb" "$repo/modules/gui/qt/shaders/PlayerFrost.frag"
cat >"$scratch/shaders.qrc" <<'XML'
<RCC><qresource prefix="/shaders"><file>PlayerFrost.frag.qsb</file></qresource></RCC>
XML
rcc -o "$scratch/shaders.cpp" "$scratch/shaders.qrc"
qtinc=$(pkg-config --variable=includedir Qt6Gui)
qtver=$(pkg-config --modversion Qt6Gui)
c++ -std=c++17 -fPIC -Wall -Wextra -Werror \
    $(pkg-config --cflags Qt6Quick) -I"$qtinc/QtGui/$qtver/QtGui" -I"$qtinc/QtCore/$qtver" \
    "$repo/modules/gui/qt/terrikon/player_styles.cpp" \
    "$repo/test/terrikon/player_frosted.cpp" "$scratch/shaders.cpp" \
    $(pkg-config --libs Qt6Quick) -o "$scratch/test"
QT_QPA_PLATFORM="${QT_QPA_PLATFORM:-vkkhrdisplay}" QT_QPA_DISABLE_INPUT=1 XDG_CACHE_HOME="$scratch/cache" \
    "$scratch/test" "$repo/test/terrikon/player_frosted.qml" "$output"
QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software XDG_CACHE_HOME="$scratch/cache" \
    "$scratch/test" "$repo/test/terrikon/player_frosted.qml" "$output" --software
