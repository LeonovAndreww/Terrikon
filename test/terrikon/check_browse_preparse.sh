#!/bin/sh
# Run against a built Linux Meson tree with filesystem and directory demux.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
build=${VLC_BUILD:?Set VLC_BUILD to the absolute path of a built VLC tree}
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM

${CC:-cc} -std=gnu11 -Wall -Wextra -DHAVE_CONFIG_H \
    -I"$build" -I"$repo/include" -I"$repo/src" \
    "$repo/test/terrikon/browse_preparse.c" \
    -L"$build/src" -L"$build/lib" -lvlc -lvlccore \
    -Wl,-rpath,"$build/src" -Wl,-rpath,"$build/lib" -o "$scratch/test"
mkdir "$scratch/media"
touch "$scratch/media/local.mp4"
VLC_PLUGIN_PATH="$build/modules${VLC_PLUGIN_PATH:+:$VLC_PLUGIN_PATH}" \
    VLC_LIB_PATH="$build/modules" "$scratch/test" "$scratch/media"
