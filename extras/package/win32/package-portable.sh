#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Package an installed Windows stage without changing the installer inputs.
set -eu

if [ "$#" -ne 4 ]; then
    echo "Usage: $0 STAGE ZIP VERSION native|cross" >&2
    exit 2
fi
stage=$1
output=$2
version=$3
mode=$4
case "$version" in
    ''|.*|*.|*[!A-Za-z0-9._+-]*) echo "Invalid portable package version: $version" >&2; exit 2 ;;
esac
case "$mode" in
    native|cross) ;;
    *) echo "Unknown cache generator mode: $mode" >&2; exit 2 ;;
esac
cache=${TERRIKON_PORTABLE_CACHE:-auto}
case "$cache" in
    auto|required|off) ;;
    *) echo "TERRIKON_PORTABLE_CACHE must be auto, required or off" >&2; exit 2 ;;
esac

test -f "$stage/terrikon.exe"
test -d "$stage/plugins"
dest=$(CDPATH= cd -- "$(dirname -- "$output")" && pwd)
tmp=$(mktemp -d "$dest/.terrikon-zip.XXXXXX")
trap 'exit 1' HUP INT TERM
trap 'rm -rf -- "$tmp"' EXIT
root="Terrikon-$version"
mkdir "$tmp/$root"
for item in "$stage"/*; do
    case "${item##*/}" in
        NSIS|languages|helpers|msi|sdk|portable|*.nsi|spad*|uninstall.exe) continue ;;
    esac
    cp -pR -- "$item" "$tmp/$root/"
done
if [ -n "$(find "$tmp/$root" -type l -print -quit)" ]; then
    echo "The Windows portable package must not contain symlinks" >&2
    exit 1
fi
mkdir "$tmp/$root/portable"
# Cache entries must describe the final package's plugins, not the build tree.
rm -f -- "$tmp/$root/plugins/plugins.dat"
if [ "$cache" != off ]; then
    # A ZIP keeps local times in steps of two seconds. With one even time for
    # all plugins, the player can tell from a single file whether extraction
    # shifted them and the cache must be rebuilt.
    plugin_time=$(($(date +%s) / 2 * 2))
    find "$tmp/$root/plugins" -type f -exec touch -d "@$plugin_time" {} +
    wrapper=${VLC_EXE_WRAPPER:-wine}
    if [ "$mode" = cross ]; then
        wrapper=$(command -v "$wrapper" || :)
        if [ -n "$wrapper" ]; then
            wrapper=$(CDPATH= cd -- "$(dirname -- "$wrapper")" && pwd)/${wrapper##*/}
        fi
    fi

    run_cachegen()
    {
        cd "$tmp/$root" || return 1
        unset VLC_LIB_PATH
        if [ "$mode" = cross ] && [ -z "$wrapper" ]; then
            return 1
        fi
        if ! command -v timeout >/dev/null 2>&1; then
            echo "GNU timeout is required to run the portable cache generator." >&2
            return 1
        fi
        if [ "$mode" = native ]; then
            set -- ./vlc-cache-gen.exe plugins
        else
            set -- "$wrapper" ./vlc-cache-gen.exe plugins
        fi
        status=0
        timeout --kill-after=5s 120s "$@" || status=$?
        case "$status" in
            124|137) echo "The portable cache generator timed out." >&2 ;;
        esac
        return "$status"
    }

    cache_valid()
    {
        cache_file="$tmp/$root/plugins/plugins.dat"
        test -s "$cache_file" || return 1
        # A header-only cache means the generator could not load the modules.
        if [ -f "$tmp/$root/plugins/gui/libqt_plugin.dll" ]; then
            LC_ALL=C grep -aFq 'libqt_plugin.dll' "$cache_file"
        fi
    }

    if ! (run_cachegen) || ! cache_valid; then
        rm -f -- "$tmp/$root/plugins/plugins.dat"
        echo "Could not build the portable plugin cache; check VLC_EXE_WRAPPER and the installed package." >&2
        if [ "$cache" = required ]; then
            exit 1
        fi
        echo "The portable build will scan for plugins at startup." >&2
    else
        printf '%s\n' "$plugin_time" >"$tmp/$root/plugins/plugins.stamp"
    fi
fi

(cd "$tmp" && zip -qr -9 portable.zip "$root")
mv -f -- "$tmp/portable.zip" "$dest/${output##*/}"
