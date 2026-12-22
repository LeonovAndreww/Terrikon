#!/bin/sh
# Build the real filter against VLC core and drive it with local float blocks.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
src=${TAP_REPO:-$repo}
: "${VLC_BUILD:?set VLC_BUILD to a local Meson core build directory}"
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
${CC:-cc} -std=gnu11 -DHAVE_CONFIG_H -D__PLUGIN__ -DMODULE_STRING='"terrikon_tap"' \
    -I"$VLC_BUILD" -I"$src/include" -I"$src/modules/audio_filter" \
    "$repo/test/terrikon/tap_finite.c" -L"$VLC_BUILD/src" -Wl,-rpath,"$VLC_BUILD/src" -lvlccore -lm -o "$scratch/check"
ulimit -c 0
"$scratch/check"
