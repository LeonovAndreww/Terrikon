#!/usr/bin/env bash
# Exercise the real Qt Home page, Preferences and media library.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
build=$(realpath -- "${1:?Pass a Terrikon Meson build directory}")
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
ulimit -c 0

c++ -std=c++17 -fPIC -Wall -Wextra -Werror -I"$repo/include" -I"$build/include" \
    $(pkg-config --cflags Qt6Quick Qt6Widgets) "$repo/test/terrikon/continue_watching.cpp" \
    -L"$build/src" -lvlccore $(pkg-config --libs Qt6Quick Qt6Widgets) -o "$scratch/test"

export HOME="$scratch/home" XDG_CACHE_HOME="$scratch/cache" XDG_CONFIG_HOME="$scratch/config"
export XDG_DATA_HOME="$scratch/data" XDG_RUNTIME_DIR="$scratch/runtime"
mkdir -p "$HOME" "$XDG_CACHE_HOME" "$XDG_CONFIG_HOME" "$XDG_DATA_HOME"
mkdir -m 0700 "$XDG_RUNTIME_DIR"
export LD_LIBRARY_PATH="$build/src${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export VLC_PLUGIN_PATH="$build/modules" VLC_LIB_PATH="$build/modules" VLC_LIBEXEC_PATH="$build/modules"
export QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software LC_ALL=C.UTF-8

ffmpeg -v error -f lavfi -i 'testsrc2=size=96x54:rate=4' -t 4 -c:v rawvideo \
    -pix_fmt yuv420p -vtag I420 "$scratch/history.avi"

for phase in hide restore shown; do
    if ! timeout 35 "$scratch/test" "$phase" "$scratch/history.avi" >"$scratch/$phase.log" 2>&1; then
        cat "$scratch/$phase.log" >&2
        exit 1
    fi
    grep '^PASS' "$scratch/$phase.log"
done
