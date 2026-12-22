#!/bin/sh
# Run in a local VLC Meson build with prefetch, wav, araw and dummy modules.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
build=$(CDPATH= cd -- "${1:?pass the Meson build directory}" && pwd)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
${CC:-cc} -std=gnu17 -fPIC -shared -Wall -Wextra -Werror -DVLC_DYNAMIC_PLUGIN \
    -DMODULE_NAME=fixture '-DMODULE_STRING="fixture"' -I"$build" -I"$repo/include" \
    -I"$repo/modules" "$repo/test/terrikon/network_prefetch_access.c" \
    -L"$build/src" -lvlccore -o "$scratch/libfixture_plugin.so"
export VLC_PLUGIN_PATH="$scratch:$build/modules"
run()
{
    expected=$1; kind=$2; shift 2
    if ! timeout 5 "$build/bin/terrikon" --ignore-config --no-auto-preparse \
        --no-media-library --intf=dummy --no-audio --demux=wav --stop-time=0.05 \
        --play-and-exit --verbose=2 "$@" "terrikon-prefetch-test://$kind" >"$scratch/test.log" 2>&1; then
        cat "$scratch/test.log" >&2
        return 1
    fi
    count=$(grep -c 'prefetch.*using .* bytes buffer' "$scratch/test.log" || :)
    if [ "$count" -ne 1 ] || ! grep -q "prefetch.*using $expected bytes buffer" "$scratch/test.log"; then
        cat "$scratch/test.log" >&2
        return 1
    fi
}
run 64717597 unc --terrikon-player
run 64717597 mapped --terrikon-player
run 64717597 extended-unc --terrikon-player
run 16777216 local --terrikon-player
run 16777216 extended-local --terrikon-player
run 16777216 preparse --terrikon-player
run 64717597 legacy-default --terrikon-player
run 16777216 legacy-custom --terrikon-player
run 16777216 unc
run 16777216 unc --terrikon-player --prefetch-buffer-size=16384
run 33554432 unc --terrikon-player --prefetch-buffer-size=32768
run 16777216 unc --terrikon-player --stream-filter=
printf 'Prefetch: once per access; UNC, mapped, local, preparse and overrides OK\n'
