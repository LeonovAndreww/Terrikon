#!/usr/bin/env bash
# Player styles as JSON files: parsing, checks, fallback, inheritance, the
# user folder, and equality of the built-in files with the former values.
# Needs the Qt 6 development files (pkg-config, moc, rcc) and no display.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
qt=$repo/modules/gui/qt
tools=$(pkg-config --variable=libexecdir Qt6Core)
{
    echo '<RCC><qresource prefix="/surface-styles">'
    for f in "$qt"/style/surfaces/*.json; do echo "<file alias=\"$(basename "$f")\">$f</file>"; done
    echo '</qresource></RCC>'
} > "$scratch/styles.qrc"
"$tools/rcc" --name styles -o "$scratch/styles.cpp" "$scratch/styles.qrc"
"$tools/moc" -o "$scratch/registry.moc.cpp" "$qt/style/surface_style_registry.hpp"
c++ -std=c++17 -fPIC -Wall -Wextra -Werror $(pkg-config --cflags Qt6Quick) \
    "$repo/test/terrikon/surface_styles.cpp" "$qt/style/surface_style.cpp" \
    "$qt/style/surface_style_registry.cpp" "$scratch/registry.moc.cpp" "$scratch/styles.cpp" \
    $(pkg-config --libs Qt6Quick) -o "$scratch/test"
QT_QPA_PLATFORM=offscreen XDG_CACHE_HOME="$scratch/cache" "$scratch/test" "$repo"
