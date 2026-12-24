#!/bin/sh
# Steps back from the end of real files, with the real demuxers and decoder.
#   check_frame_back.sh PLAYER_DIR
# PLAYER_DIR holds the built libvlc, libvlccore and plugins (mp4, mkv, avcodec,
# vdummy, wdummy, adummy). CPPFLAGS must give config.h and the headers.
# For Windows: CC=x86_64-w64-mingw32-gcc RUNNER=wine
# MEDIA: a directory with the files, when ffmpeg is not in PATH.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
player=$(CDPATH= cd -- "${1:?pass the directory of the player}" && pwd)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"; rm -f "$player/frame_back.exe"' EXIT HUP INT TERM

if [ -z "${MEDIA:-}" ]; then
    MEDIA=$scratch
    for name in video sound; do
        for type in mp4 mkv; do
            set -- -f lavfi -i testsrc2=s=640x360:r=25:d=6
            [ $name = video ] || set -- "$@" -f lavfi -i sine=d=6 -c:a aac
            ffmpeg -v error "$@" -c:v libx264 -g 25 -bf 2 -pix_fmt yuv420p \
                "$MEDIA/$name.$type"
        done
    done
fi
${CC:-cc} -std=gnu17 -Wall -Wextra -Werror ${CPPFLAGS:-} \
    -I"$repo/include" -I"$repo/src" "$repo/test/terrikon/frame_back.c" \
    -L"$player" -lvlc -lvlccore -o "$player/frame_back.exe"
export LD_LIBRARY_PATH="$player${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export VLC_PLUGIN_PATH="$player/plugins"
cd "$MEDIA"
failed=0
for name in video.mp4 video.mkv sound.mp4 sound.mkv "video.mkv start-time"; do
    echo "$name: $(${RUNNER:-} "$player/frame_back.exe" ${name%% *} 6000 ${name#"${name%% *}"} \
        2>"$scratch/errors" || :)" >"$scratch/result"
    cat "$scratch/result"
    grep -q ': ok' "$scratch/result" || failed=1
done
exit $failed
