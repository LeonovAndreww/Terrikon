#!/usr/bin/env bash
# Linux integration check. Run where the Qt and FFmpeg build dependencies
# are available (inside the build container for a containerized build).
set -euo pipefail

build=$(cd "${1:?Pass the path to a completed Qt-enabled build}" && pwd)
repo=$(cd "$(dirname "$0")/../.." && pwd)
mode=${2:-}
if [[ "$mode" == --compile-only || "$mode" == --run-only ]]; then
    scratch=$(cd "${3:?Pass the test directory}" && pwd)
else
    scratch=$(mktemp -d)
    trap 'rm -rf -- "$scratch"' EXIT
fi

if [[ -f "$build/meson-info/meson-info.json" ]]; then
    objects="$build/modules/libqt_plugin.so.p"
    deps=("$objects/gui_qt_terrikon_media_tools.cpp.o"
          "$objects/gui_qt_terrikon_media_task_limit.cpp.o"
          "$objects/meson-generated_moc_media_tools.cpp.o"
          "$objects/gui_qt_terrikon_components.cpp.o"
          "$objects/meson-generated_moc_components.cpp.o"
          "$objects/gui_qt_dialogs_dialogs_dialogmodel.cpp.o"
          "$objects/meson-generated_moc_dialogmodel.cpp.o"
          "$build/modules/gui/qt/libqt_smart_clip.a")
    libcore="$build/src"
else
    objects="$build/modules/gui/qt/terrikon/.libs"
    deps=("$objects/libqt_plugin_la-media_tools.o"
          "$objects/libqt_plugin_la-media_task_limit.o"
          "$objects/libqt_plugin_la-media_tools.moc.o"
          "$objects/libqt_plugin_la-components.o"
          "$objects/libqt_plugin_la-components.moc.o"
          "$build/modules/gui/qt/dialogs/dialogs/.libs/libqt_plugin_la-dialogmodel.o"
          "$build/modules/gui/qt/dialogs/dialogs/.libs/libqt_plugin_la-dialogmodel.moc.o"
          "$build/modules/gui/qt/.libs/libqt_smart_clip.a")
    libcore="$build/src/.libs"
fi

if [[ "$mode" != --run-only ]]; then
    for test in clip_copy_pipeline smart_clip_pipeline clip_save_as; do
        c++ -std=c++17 -fPIC -Wall -Wextra -Werror -I"$repo/modules/gui/qt" \
            $(pkg-config --cflags Qt6Widgets Qt6Test) "$repo/test/terrikon/$test.cpp" "${deps[@]}" \
            -L"$libcore" -lvlccore $(pkg-config --libs Qt6Widgets Qt6Test libavformat libavcodec libavutil) \
            -ldl -pthread -o "$scratch/$test"
    done
    if [[ "$mode" == --compile-only ]]; then
        exit
    fi
fi

export LD_LIBRARY_PATH="$libcore${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export XDG_DATA_HOME="$scratch/data" XDG_CACHE_HOME="$scratch/cache"
ffmpeg -v error -f lavfi -i testsrc2=size=160x90:rate=10:d=5 \
    -f lavfi -i sine=440:d=5 -f lavfi -i sine=880:d=5 \
    -map 0:v -map 1:a -map 2:a -c:v mpeg4 -c:a:0 pcm_s16le -c:a:1 aac "$scratch/mixed.mkv"
"$scratch/clip_copy_pipeline" "$scratch/mixed.mkv" "$scratch"
QT_QPA_PLATFORM="${QT_QPA_PLATFORM:-offscreen}" "$scratch/clip_save_as" "$scratch/mixed.mkv"
python3 "$repo/test/terrikon/check_smart_clip.py" "$scratch/smart_clip_pipeline" "$scratch"
