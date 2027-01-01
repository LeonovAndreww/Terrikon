#!/bin/sh
# Real Linux VLC core + dynamically linked medialibrary plugin. Pass a Meson
# or Autotools build directory. Set VLC_PLUGIN_PATH to test another plugin
# directory against the same core. A nonzero process exit is a failure even
# if the test completed its database checks before finalization.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
build=$(realpath -- "${1:?Pass the Linux build directory}")
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
ulimit -c 0
core="$build/src"
lib="$build/lib"
if [ ! -f "$core/libvlccore.so" ] && [ -f "$core/.libs/libvlccore.so" ]; then
    core="$core/.libs"
    lib="$lib/.libs"
fi
${CXX:-c++} -std=c++17 -Wall -Wextra -Werror -I"$repo/include" -I"$build/include" \
    "$repo/test/terrikon/medialibrary_shutdown.cpp" "$core/libvlccore.so" \
    -o "$scratch/test"
export HOME="$scratch/home" XDG_CONFIG_HOME="$scratch/config" XDG_CACHE_HOME="$scratch/cache"
export XDG_DATA_HOME="$scratch/data" XDG_RUNTIME_DIR="$scratch/runtime"
mkdir -p "$HOME" "$XDG_CONFIG_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME"
mkdir -m 0700 "$XDG_RUNTIME_DIR"
export VLC_PLUGIN_PATH="${VLC_PLUGIN_PATH:-$build/modules}"
# VLC_PLUGIN_PATH adds to the installed plugins. Keep that second copy of the
# module out of both sides of an A/B run, even when using an installed core.
export VLC_LIB_PATH="$scratch"
export LD_LIBRARY_PATH="$core:$lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
# The file is only a history entry; no network or decoding is involved.
touch "$scratch/sample.mp4"
shift
if [ "$#" -eq 0 ]; then set -- reopen busy overlap; fi
for phase do
    case "$phase" in reopen|busy|overlap) ;; *) exit 2 ;; esac
    mkdir "$scratch/$phase"
    if [ "$phase" = busy ]; then
        # A missing dependency can also leave the media library unavailable,
        # particularly when a cached plugin still advertises its options.
        status=0
        timeout 45 "$scratch/test" "$phase" "$scratch/$phase" "file://$scratch/sample.mp4" \
            >"$scratch/busy.log" 2>&1 || status=$?
        cat "$scratch/busy.log" >&2
        if [ "$status" -ne 0 ]; then exit "$status"; fi
        if ! grep -Fq 'Could not lock medialibrary (' "$scratch/busy.log"; then
            printf '%s\n' 'FAIL busy: medialibrary did not report refusing the lock' >&2
            exit 1
        fi
    else
        timeout 45 "$scratch/test" "$phase" "$scratch/$phase" "file://$scratch/sample.mp4"
    fi
    # Destructors in the loaded libraries can still fail after main returns.
    printf 'PASS %s\n' "$phase"
done
