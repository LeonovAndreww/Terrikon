#!/usr/bin/env bash
# Linux integration check; takes the path to a completed Qt-enabled Meson build.
set -euo pipefail

build=$(cd "${1:?Pass the path to a Qt-enabled Meson build}" && pwd)
repo=$(cd "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
objects="$build/modules/libqt_plugin.so.p"
source_dir=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["directories"]["source"])' \
    "$build/meson-info/meson-info.json")

compile_test() {
    c++ -std=c++17 -fPIC -Wall -Wextra -Werror -I"$source_dir/modules/gui/qt" \
        $(pkg-config --cflags Qt6Widgets) "$repo/test/terrikon/$1.cpp" \
        "$objects/gui_qt_terrikon_media_tools.cpp.o" "$objects/meson-generated_moc_media_tools.cpp.o" \
        "$objects/gui_qt_terrikon_components.cpp.o" "$objects/meson-generated_moc_components.cpp.o" \
        -L"$build/src" -lvlccore $(pkg-config --libs Qt6Widgets) -ldl -pthread -o "$scratch/$1"
}

ffmpeg -v error -f lavfi -i testsrc2=size=160x90:rate=10:d=5 \
    -f lavfi -i sine=440:d=5 -f lavfi -i sine=880:d=5 \
    -map 0:v -map 1:a -map 2:a -c:v mpeg4 -c:a:0 pcm_s16le -c:a:1 aac "$scratch/mixed.mkv"
mkdir "$scratch/cancelled" "$scratch/run"
chmod 700 "$scratch/run"
compile_test clip_copy_pipeline
compile_test clip_cancel_pipeline

export LD_LIBRARY_PATH="$build/src${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export XDG_DATA_HOME="$scratch/data" XDG_CACHE_HOME="$scratch/cache" XDG_RUNTIME_DIR="$scratch/run"
"$scratch/clip_copy_pipeline" "$scratch/mixed.mkv" "$scratch"

# Let the test connect to the QProcess before the encoder can complete.
# Upon release, the same PID execs real FFmpeg.
export TERRIKON_TEST_FFMPEG="$(command -v ffmpeg)"
export TERRIKON_TEST_GATE="$scratch/release-"
mkdir "$scratch/tools"
cat >"$scratch/tools/ffmpeg" <<'GATE'
#!/bin/sh
if [ "$2" != -encoders ]; then
    attempts=0
    gate="$TERRIKON_TEST_GATE$$"
    until [ -e "$gate" ]; do
        attempts=$((attempts + 1))
        [ "$attempts" -lt 300 ] || exit 23
        sleep .01
    done
    if [ -s "$gate" ]; then
        set -- -re "$@"
    fi
fi
exec "$TERRIKON_TEST_FFMPEG" "$@"
GATE
chmod +x "$scratch/tools/ffmpeg"
QT_QPA_PLATFORM=offscreen "$scratch/clip_cancel_pipeline" \
    "$scratch/mixed.mkv" "$scratch/cancelled" "$scratch/tools/ffmpeg"
"$TERRIKON_TEST_FFMPEG" -v error -i "$scratch/cancelled/take_2.mkv" -f null -
