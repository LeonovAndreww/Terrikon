#!/usr/bin/env bash
# Exercise the packaged Qt preferences, including a fresh process after Save.
# Pass a Meson build with qt, vlc-qt-check, freetype, playlist, adummy,
# memory-keystore, and their dependencies built. For an X11-only Qt build,
# run under its normal display server instead of using this offscreen check.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
build=$(realpath -- "${1:?Pass a Terrikon Meson build directory}")
output=$(realpath -m -- "${2:?Pass an output directory for the PNGs}")
mkdir -p "$output"
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
ulimit -c 0

c++ -std=c++17 -fPIC -Wall -Wextra -Werror \
    $(pkg-config --cflags Qt6Quick Qt6Widgets) "$repo/test/terrikon/player_appearance.cpp" \
    -L"$build/src" -lvlccore $(pkg-config --libs Qt6Quick Qt6Widgets) -o "$scratch/test"

export HOME="$scratch/home" XDG_CACHE_HOME="$scratch/cache" XDG_CONFIG_HOME="$scratch/config"
export XDG_DATA_HOME="$scratch/data" XDG_RUNTIME_DIR="$scratch/runtime"
mkdir -p "$HOME" "$XDG_CACHE_HOME" "$XDG_CONFIG_HOME" "$XDG_DATA_HOME"
mkdir -m 0700 "$XDG_RUNTIME_DIR"
export LD_LIBRARY_PATH="$build/src${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export VLC_PLUGIN_PATH="$build/modules" VLC_LIBEXEC_PATH="$build/modules"
export QT_QPA_PLATFORM="${QT_QPA_PLATFORM:-offscreen}" QT_QUICK_BACKEND=software LC_ALL=C.UTF-8

timeout 30 "$scratch/test" "$output" edit
timeout 30 "$scratch/test" "$output" restart
