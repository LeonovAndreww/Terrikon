#!/bin/sh
# An installed tree must fit beside the VLC of a distribution.
# usage: check_unix_install.sh DESTDIR   (as given to "make install")
set -eu
dest=${1:?usage: check_unix_install.sh DESTDIR}
fail=0

# Everything is in a directory called terrikon or has the name in its own.
others=$(cd "$dest" && find . \( -type f -o -type l \) ! -path '*/terrikon/*' \
    ! -name '*terrikon*' | sort)
if [ -n "$others" ]; then
    echo "Files a VLC package may own as well:"
    echo "$others"
    fail=1
fi

# The programs must load their own libvlccore, not the first one found.
for lib in $(find "$dest" -name 'libvlccore.so.*' -type f); do
    dir=${lib#"$dest"}
    dir=${dir%/*}
    for program in $(find "$dest" -path '*/bin/terrikon' -o -name vlc-cache-gen \
            -o -name vlc-preparser); do
        readelf -d "$program" | grep -E '\((RPATH|RUNPATH)\)' | grep -qF "$dir" || {
            echo "${program#"$dest"} has no run path to $dir"
            fail=1
        }
    done
done

for entry in $(find "$dest" -path '*/applications/*.desktop'); do
    if grep -qiE '(^Icon=|^Exec=|^Name.*)vlc|^Name\[?.*VLC' "$entry"; then
        echo "${entry#"$dest"} still names VLC"
        fail=1
    fi
    icon=$(sed -n 's/^Icon=//p' "$entry")
    [ -n "$(find "$dest" -path "*/icons/hicolor/*/apps/$icon.png")" ] || {
        echo "${entry#"$dest"}: no icon $icon"
        fail=1
    }
    ! command -v desktop-file-validate >/dev/null || desktop-file-validate "$entry" || fail=1
done
[ "$fail" -ne 0 ] || echo "ok: nothing in common with a VLC package"
exit "$fail"
