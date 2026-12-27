#!/bin/sh
# Real Linux VLC core + dynamically linked medialibrary plugin. Pass the Meson
# build directory (or an equivalent staged tree); VLC_PLUGIN_PATH can override
# the module directory for an A/B run. A nonzero process exit is a failure even
# if the test completed its database checks before finalization.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
build=$(realpath -- "${1:?Pass the Linux build directory}")
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
ulimit -c 0
${CXX:-c++} -std=c++17 -Wall -Wextra -Werror -I"$repo/include" -I"$build/include" \
    "$repo/test/terrikon/medialibrary_shutdown.cpp" -L"$build/src" -lvlccore \
    -o "$scratch/test"
export HOME="$scratch/home" XDG_CONFIG_HOME="$scratch/config" XDG_CACHE_HOME="$scratch/cache"
export XDG_DATA_HOME="$scratch/data" XDG_RUNTIME_DIR="$scratch/runtime"
mkdir -p "$HOME" "$XDG_CONFIG_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME"
mkdir -m 0700 "$XDG_RUNTIME_DIR"
export VLC_PLUGIN_PATH="${VLC_PLUGIN_PATH:-$build/modules}"
export LD_LIBRARY_PATH="$build/src:$build/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
# The file is only a history entry; no network or decoding is involved.
touch "$scratch/sample.mp4"
shift
if [ "$#" -eq 0 ]; then set -- reopen busy overlap; fi
for phase do
    case "$phase" in reopen|busy|overlap) ;; *) exit 2 ;; esac
    mkdir "$scratch/$phase"
    timeout 45 "$scratch/test" "$phase" "$scratch/$phase" "file://$scratch/sample.mp4"
done
