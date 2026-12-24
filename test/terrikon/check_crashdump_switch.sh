#!/bin/sh
# When the player registers its crash handlers. Uses MinGW-w64 and Wine; no
# dump is written. VLC_BUILD: a Windows build directory with config.h.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
: "${VLC_BUILD:?set VLC_BUILD to a Windows build directory with config.h}"
scratch=$(mktemp -d)
trap 'wineserver -k 2>/dev/null && wineserver -w || :; chmod -R u+rwx "$scratch"; rm -rf "$scratch"' EXIT
trap 'exit 1' HUP INT TERM
export WINEPREFIX="$scratch/prefix" WINEDEBUG=-all
mkdir "$scratch/app"
${CC:-x86_64-w64-mingw32-gcc} -std=gnu17 -Wall -DUNICODE -D_UNICODE -DHAVE_CONFIG_H \
    -I"$VLC_BUILD" -I"$VLC_BUILD/include" -I"$repo/include" \
    "$repo/test/terrikon/crashdump_switch.c" "$repo/bin/terrikon_portable_import.c" \
    -lole32 -luuid -o "$scratch/app/player.exe"
cd "$scratch/app"
wine cmd /c exit 2>/dev/null
roaming=$(find "$WINEPREFIX/drive_c/users" -type d -path '*/AppData/Roaming' | grep -v /Public/ | head -1)
installed=$roaming/terrikon
portable=$scratch/app/portable/terrikon
name=crashdump-disabled
failed=0

# check LABEL EXPECTED [OPTIONS]
check()
{
    label=$1 expected=$2
    shift 2
    got=$(wine ./player.exe "$@" 2>/dev/null | tr -d '\r')
    if [ "$got" = "$expected" ]; then
        echo "ok: $label"
    else
        echo "FAILED: $label: '$got', not '$expected'"
        failed=1
    fi
}
on="own=1 breakpad=1 warned=0"
off="own=0 breakpad=0 warned=0"
unknown="own=0 breakpad=0 warned=1"

# cases LABEL PROFILE
cases()
{
    check "$1, no file" "$on"
    : >"$2/$name"
    check "$1, file" "$off"
    check "$1, file, --crashdump" "$on" --crashdump
    check "$1, file, last option on" "$on film.mkv" --no-crashdump film.mkv --crashdump
    check "$1, file, last option off" "$off film.mkv" --crashdump --no-crashdump film.mkv
    rm "$2/$name"
    check "$1, no file, --no-crashdump" "$off" --no-crashdump
    mkdir "$2/$name"
    check "$1, folder" "$unknown"
    check "$1, folder, --crashdump" "$on" --crashdump
    rmdir "$2/$name"
}

rm -rf "$installed"
check "installed, no profile" "$on"
mkdir -p "$installed"
cases installed "$installed"

# A portable copy does not look into the other profile, nor the reverse
: >"$installed/$name"
mkdir -p "$portable"
cases portable "$portable"
rm "$installed/$name"
: >"$portable/$name"
mv portable elsewhere
check "installed, file of a portable copy elsewhere" "$on"
exit $failed
