#!/bin/sh
# Run with a local VLC Meson build including prefetch, wav, araw, adummy,
# audio_format and float_mixer. No drive or network fault is required.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
build=$(CDPATH= cd -- "${1:?pass the Meson build directory}" && pwd)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
${CC:-cc} -std=gnu17 -fPIC -shared -Wall -Wextra -Werror -DVLC_DYNAMIC_PLUGIN \
    -DMODULE_NAME=read_error_fixture '-DMODULE_STRING="read_error_fixture"' \
    -I"$build" -I"$repo/include" "$repo/test/terrikon/file_read_error_access.c" \
    -L"$build/src" -lvlccore -o "$scratch/libread_error_fixture_plugin.so"
${CC:-cc} -std=gnu17 -Wall -Wextra -Werror -I"$repo/include" \
    "$repo/test/terrikon/file_read_error.c" -L"$build/lib" -lvlc -o "$scratch/player"
export LD_LIBRARY_PATH="$build/src:$build/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export VLC_PLUGIN_PATH="$scratch:$build/modules"
export HOME="$scratch"
if ! timeout 45 "$scratch/player" > "$scratch/player.log" 2>&1; then
    cat "$scratch/player.log" >&2
    exit 1
fi
grep '^fault=\|^stop time' "$scratch/player.log"
