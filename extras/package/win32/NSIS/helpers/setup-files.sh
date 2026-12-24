#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# List what the setup extracts from the current directory, as an INI file the
# setup can search. Run by makensis, so the list always matches the package.
set -eu

payload()
{
    for file in *.dll *.txt terrikon.exe vlc-cache-gen.exe vlc-preparser.exe; do
        if [ -f "$file" ]; then printf '%s\n' "$file"; fi
    done
    for dir in plugins locale hrtfs skins lua; do
        if [ -d "$dir" ]; then
            find "$dir" -type f ! -name '*.pdb' ! -name '*.dll.a' ! -path plugins/plugins.dat
        fi
    done
    # Written by the setup itself
    printf '%s\n' plugins/plugins.dat 'Terrikon Website.url' Documentation.url
}

list=$(payload | LC_ALL=C sort)
# The log and the INI file are read in the ANSI code page of the user's system.
if printf '%s\n' "$list" | LC_ALL=C grep -q '[^ -~]\|[=;*?]'; then
    echo "A packaged file name cannot be recorded for the uninstaller" >&2
    exit 1
fi

{
    echo '[files]'
    printf '%s\n' "$list" | sed 's|/|\\|g; s|$|=1|'
    # Logs of the setups up to terrikon.7 also name files the user had put
    # into these folders. Only these entries, no longer packaged or absent
    # from one of the variants, are known to be Terrikon's.
    cat <<'EARLIER'
[earlier]
vlc-help.txt=1
lua\playlist\mpora.luac=1
plugins\codec\librav1e_plugin.dll=1
plugins\video_filter\libpl_scale_plugin.dll=1
plugins\video_output\libplacebo_gl_plugin.dll=1
plugins\video_output\libplacebo_plugin.dll=1
plugins\video_output\libplacebo_vk_plugin.dll=1
plugins\video_output\libvk_win32_plugin.dll=1
EARLIER
} | awk '{ printf "%s\r\n", $0 }' >"$1"
