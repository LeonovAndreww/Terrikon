#!/usr/bin/env bash
# Every setting of Preferences > Interface has a picture, a sentence and a
# working reset; edits are drafts; the panel follows focus and pointer.
# Needs a VLC build directory (for libvlccore) and Qt development tools.
# Other arguments go to the program, for example --shots FOLDER.
# To cross-compile, set CXX, MOC, UIC, QT_CFLAGS, QT_LIBS, VLC_LIBS,
# EXEEXT and RUN.
set -euo pipefail
build=$(cd "${1:?provide the VLC build directory}" && pwd)
shift
repo=$(cd "$(dirname "$0")/../.." && pwd)
qt=$repo/modules/gui/qt
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
tools=${QT_TOOLS:-$(pkg-config --variable=libexecdir Qt6Core 2>/dev/null || true)}
"${UIC:-$tools/uic}" -tr qtr --include qt.hpp "$qt/dialogs/preferences/sprefs_interface.ui" \
    -o "$scratch/ui_sprefs_interface.h"
prefs=$qt/dialogs/preferences
sources=("$repo/test/terrikon/settings_page.cpp" "$prefs/settings_table.cpp" "$prefs/settings_pictures.cpp"
    "$prefs/settings_page_model.cpp" "$prefs/settings_preview_panel.cpp" "$prefs/surface_style_editor.cpp"
    "$qt/style/surface_style.cpp" "$qt/style/surface_style_registry.cpp" "$qt/terrikon/settings_preview.cpp")
for header in "$prefs/settings_page_model" "$prefs/settings_preview_panel" "$prefs/surface_style_editor" \
              "$qt/style/surface_style_registry" "$qt/terrikon/settings_preview"; do
    "${MOC:-$tools/moc}" "$header.hpp" -o "$scratch/$(basename "$header").moc.cpp"
    sources+=("$scratch/$(basename "$header").moc.cpp")
done
# shellcheck disable=SC2206
sources+=(${EXTRA_SOURCES:-}) # static Qt plugins, for example
objects=()
for source in "${sources[@]}"; do
    object=$scratch/$(basename "$source").o
    # Intentional splitting: the variables hold several arguments.
    # shellcheck disable=SC2086
    "${CXX:-c++}" -std=c++17 -fPIC -Wall -Wextra -Wno-unused-parameter -DQT_GUI_LIB -DHAVE_CONFIG_H -D__PLUGIN__ \
        -I"$scratch" -I"$build" -I"$build/include" -I"$repo/include" -I"$qt" -I"$prefs" \
        ${QT_CFLAGS:-$(pkg-config --cflags Qt6Widgets Qt6Test)} -c "$source" -o "$object" &
    objects+=("$object")
    [ $((${#objects[@]} % ${JOBS:-4})) != 0 ] || wait
done
wait
# shellcheck disable=SC2086
"${CXX:-c++}" "${objects[@]}" ${QT_LIBS:-$(pkg-config --libs Qt6Widgets Qt6Test)} \
    ${VLC_LIBS:--L$build/src -lvlccore -Wl,-rpath,$build/src} -o "$scratch/test${EXEEXT:-}"
# shellcheck disable=SC2086
${RUN:-} "$scratch/test${EXEEXT:-}" -platform offscreen "$@" "$repo"
