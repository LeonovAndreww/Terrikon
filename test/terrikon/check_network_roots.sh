#!/bin/sh
# Which saved folders need the network, asked of the real media library.
#   check_network_roots.sh PLAYER_DIR
# PLAYER_DIR holds the built libvlccore. CPPFLAGS must give config.h, the
# headers of medialibrary and those of sqlite; LDFLAGS their libraries.
# For Windows: CXX=x86_64-w64-mingw32-g++ RUNNER=wine
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
player=$(CDPATH= cd -- "${1:?pass the directory of the player}" && pwd)
scratch=$(mktemp -d "$player/network_roots.XXXXXX")
trap 'rm -rf "$scratch" "$player/network_roots.exe"' EXIT HUP INT TERM

ml=$repo/modules/misc/medialibrary
awk '/^int MediaLibrary::Control/ { exit }
     found { print }
     /^bool MediaLibrary::Init/ { init = 1 }
     init && /^}/ { found = 1 }' "$ml/medialibrary.cpp" >"$scratch/network_roots_query.inc"
grep -q hasNetworkEntryPoints "$scratch/network_roots_query.inc"
${CXX:-c++} -std=c++17 -Wall -Wextra ${CPPFLAGS:-} -DMODULE_STRING='"test"' \
    -I"$repo/include" -I"$scratch" "$repo/test/terrikon/network_roots.cpp" \
    "$ml"/fs/fs.cpp "$ml"/fs/device.cpp "$ml"/fs/directory.cpp "$ml"/fs/file.cpp \
    "$ml"/fs/util.cpp -L"$player" ${LDFLAGS:-} \
    -lmedialibrary -lsqlite3 -lutf8proc -lvlccore ${LIBS:-} -o "$player/network_roots.exe"
export LD_LIBRARY_PATH="$player${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
cd "$player"
${RUNNER:-} ./network_roots.exe "${scratch##*/}"
