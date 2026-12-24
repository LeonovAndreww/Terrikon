#!/bin/sh
# Run the portable launcher tests on Windows, or with MinGW-w64 and Wine.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
# Wine writes its registry into the prefix until its server has stopped.
trap 'wineserver -k 2>/dev/null && wineserver -w || :; rm -rf "$scratch"' EXIT
trap 'exit 1' HUP INT TERM
export WINEPREFIX="$scratch/prefix" WINEDEBUG=-all
CC=${CC:-x86_64-w64-mingw32-gcc}
wrapper=${VLC_EXE_WRAPPER-wine}

mkdir "$scratch/profile" "$scratch/cache"
$CC -Wall -Werror -UNDEBUG -D_WIN32_WINNT=0x0601 -I"$repo/include" -I"$repo/bin" \
    "$repo/test/terrikon/portable_profile_startup.c" "$repo/bin/terrikon_portable_import.c" \
    -lole32 -o "$scratch/profile.exe"
(cd "$scratch/profile" && $wrapper ../profile.exe)

$CC -Wall -Werror -UNDEBUG -D_WIN32_WINNT=0x0601 -I"$repo/include" -I"$repo/bin" \
    "$repo/test/terrikon/portable_plugin_cache.c" -o "$scratch/cache.exe"
(cd "$scratch/cache" && $wrapper ../cache.exe)
