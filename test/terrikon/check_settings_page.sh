#!/usr/bin/env bash
# Every setting on the pages of Preferences has a sentence, a working reset and,
# where it helps, two different pictures; the panel follows focus and pointer; Save keeps the edits of
# all views and Cancel keeps none. Runs the real dialog without a player.
# Needs a VLC build directory (for libvlccore), Python and Qt development tools.
# Other arguments go to the program, for example --shots FOLDER.
# To cross-compile, set CXX, MOC, UIC, RCC, QT_CFLAGS, QT_LIBS, VLC_LIBS,
# EXEEXT and RUN.
set -euo pipefail
build=$(cd "${1:?provide the VLC build directory}" && pwd)
shift
repo=$(cd "$(dirname "$0")/../.." && pwd)
qt=$repo/modules/gui/qt
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
tools=${QT_TOOLS:-$(pkg-config --variable=libexecdir Qt6Core 2>/dev/null || true)}
prefs=$qt/dialogs/preferences
for form in "$prefs"/*.ui; do
    "${UIC:-$tools/uic}" -tr qtr --include qt.hpp "$form" -o "$scratch/ui_$(basename "$form" .ui).h"
done
python3 "$qt/scripts/genqrc.py" -o "$scratch/styles.qrc" --prefix surface-styles --json-directory "$qt/style/surfaces"
"${RCC:-$tools/rcc}" --binary --no-zstd -o "$scratch/styles.rcc" "$scratch/styles.qrc"
"${RCC:-$tools/rcc}" --binary --no-zstd -o "$scratch/assets.rcc" "$qt/assets.qrc"
stubs=$repo/test/terrikon/preferences_stubs
classes=("$prefs/preferences" "$prefs/simple_preferences" "$prefs/complete_preferences" "$prefs/expert_view"
    "$prefs/expert_model" "$prefs/preferences_widgets" "$prefs/settings_page_model" "$prefs/settings_preview_panel"
    "$prefs/surface_style_editor" "$qt/style/surface_style_registry" "$qt/terrikon/settings_preview"
    "$qt/util/color_scheme_model" "$qt/util/vlchotkeyconverter" "$stubs/maininterface/mainctx" "$stubs/terrikon/components")
sources=("$repo/test/terrikon/settings_page.cpp" "$prefs/settings_table.cpp" "$prefs/settings_pictures.cpp"
    "$prefs/settings_media_pictures.cpp"
    "$qt/style/surface_style.cpp" "$qt/terrikon/window_theme.cpp" "$qt/util/qt_dirs.cpp")
for class in "${classes[@]}"; do
    "${MOC:-$tools/moc}" "$class.hpp" -o "$scratch/$(basename "$class").moc.cpp"
    sources+=("$scratch/$(basename "$class").moc.cpp")
    [ ! -f "$class.cpp" ] || sources+=("$class.cpp")
done
# shellcheck disable=SC2206
sources+=(${EXTRA_SOURCES:-}) # static Qt plugins, for example
objects=()
for source in "${sources[@]}"; do
    object=$scratch/$(basename "$source").o
    # Intentional splitting: the variables hold several arguments.
    # shellcheck disable=SC2086
    "${CXX:-c++}" -std=c++17 -fPIC -Wall -Wextra -Wno-unused-parameter -DQT_GUI_LIB -DHAVE_CONFIG_H -D__PLUGIN__ -DUPDATE_CHECK \
        -I"$stubs" -I"$scratch" -I"$build" -I"$build/include" -I"$repo/include" -I"$qt" -I"$prefs" \
        ${QT_CFLAGS:-$(pkg-config --cflags Qt6Widgets Qt6Qml Qt6Test)} -c "$source" -o "$object" &
    objects+=("$object")
    [ $((${#objects[@]} % ${JOBS:-4})) != 0 ] || wait
done
wait
# shellcheck disable=SC2086
"${CXX:-c++}" "${objects[@]}" ${QT_LIBS:-$(pkg-config --libs Qt6Widgets Qt6Qml Qt6Test)} \
    ${VLC_LIBS:--L$build/src -lvlccore -Wl,-rpath,$build/src} -o "$scratch/test${EXEEXT:-}"
# shellcheck disable=SC2086
${RUN:-} "$scratch/test${EXEEXT:-}" -platform offscreen \
    --resources "$scratch/styles.rcc" --resources "$scratch/assets.rcc" "$@" "$repo"
