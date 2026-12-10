#!/usr/bin/env bash
# Linux integration check; takes the path to a completed Qt-enabled Meson build.
set -euo pipefail

build=$(cd "${1:?Pass the path to a Qt-enabled Meson build}" && pwd)
repo=$(cd "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
objects="$build/modules/libqt_plugin.so.p"
source_dir=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["directories"]["source"])'     "$build/meson-info/meson-info.json")

ffmpeg -v error -f lavfi -i testsrc2=size=160x90:rate=10:d=5     -f lavfi -i sine=440:d=5 -f lavfi -i sine=880:d=5     -map 0:v -map 1:a -map 2:a -c:v mpeg4 -c:a:0 pcm_s16le -c:a:1 aac "$scratch/mixed.mkv"
ffmpeg -v error -f lavfi -i testsrc2=size=160x96:rate=30:d=8 \
    -f lavfi -i sine=440:d=8 -c:v libx264 -profile:v high -g 60 -bf 2 \
    -x264-params open-gop=0:scenecut=0 -c:a aac "$scratch/smart.mp4"

c++ -std=c++17 -fPIC -Wall -Wextra -Werror -I"$source_dir/modules/gui/qt"     $(pkg-config --cflags Qt6Widgets) "$repo/test/terrikon/clip_copy_pipeline.cpp"     "$objects/gui_qt_terrikon_media_tools.cpp.o" "$objects/gui_qt_terrikon_clip_smart.cpp.o" "$objects/meson-generated_moc_media_tools.cpp.o"     "$objects/gui_qt_terrikon_components.cpp.o" "$objects/meson-generated_moc_components.cpp.o"     -L"$build/src" -lvlccore $(pkg-config --libs Qt6Widgets) -ldl -pthread -o "$scratch/test"

export LD_LIBRARY_PATH="$build/src${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export XDG_DATA_HOME="$scratch/data" XDG_CACHE_HOME="$scratch/cache"
"$scratch/test" "$scratch/mixed.mkv" "$scratch" "$scratch/smart.mp4"
