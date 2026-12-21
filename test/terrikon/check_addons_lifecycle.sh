#!/bin/sh
# Pass a completed shared-library Linux build. The fixture uses no network.
set -eu
build=$(CDPATH= cd -- "${1:?Pass the path to a completed VLC build}" && pwd)
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
if [ -f "$build/src/.libs/libvlccore.so" ]; then
    core=$build/src/.libs
    lib=$build/lib/.libs
else
    core=$build/src
    lib=$build/lib
fi
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
mkdir "$scratch/plugins"
${CC:-cc} -std=gnu11 -fPIC -shared -DVLC_DYNAMIC_PLUGIN -DMODULE_NAME=fixture \
    '-DMODULE_STRING="fixture"' -I"$repo/include" -I"$build" \
    "$repo/test/terrikon/addons_lifecycle_plugin.c" -L"$core" -lvlccore \
    -o "$scratch/plugins/libfixture_plugin.so"
${CC:-cc} -std=gnu11 -I"$repo/include" -I"$build" \
    "$repo/test/terrikon/addons_lifecycle.c" -L"$lib" -L"$core" -lvlc -lvlccore \
    -pthread -o "$scratch/lifecycle"
VLC_PLUGIN_PATH="$scratch/plugins" LD_LIBRARY_PATH="$lib:$core${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
    timeout 10 "$scratch/lifecycle"
