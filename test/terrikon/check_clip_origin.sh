#!/usr/bin/env bash
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
b=$(cd "${1:?Qt-enabled Meson build required}" && pwd)
root=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["directories"]["source"])' "$b/meson-info/meson-info.json")
stage=$(mktemp -d)
mode=${2:-switch}
case "$mode" in
    switch|same-name|current|reopen|range|error|copy|baseline) ;;
    *) echo "Unsupported offscreen mode: $mode" >&2; exit 2 ;;
esac
p="$stage/profile"
mkdir -p "$p"/{home,cache,conf,data,runtime} "$stage/media" "$stage/temp"
chmod 700 "$p/runtime"
app=
cleanup() {
    touch "$stage/A.release" "$stage/B.release"
    if [ -n "$app" ]; then
        kill "$app" 2>/dev/null || true
        wait "$app" 2>/dev/null || true
    fi
    rm -rf -- "$stage"
}
trap cleanup EXIT
export QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software
export LC_ALL=C.UTF-8 LANGUAGE=C
export HOME="$p/home" XDG_CONFIG_HOME="$p/conf" XDG_DATA_HOME="$p/data" XDG_CACHE_HOME="$p/cache"
export TMPDIR="$stage/temp" XDG_RUNTIME_DIR="$p/runtime" PYTHONDONTWRITEBYTECODE=1
unset CLIP_ORIGIN_SCREENSHOTS
export VLC_LIB_PATH="$b/modules" VLC_PLUGIN_PATH="$b/modules" VLC_LIBEXEC_PATH="$b/modules"
export LD_LIBRARY_PATH="$b/src:$b/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
tools="$XDG_DATA_HOME/terrikon/tools"
mkdir -p "$tools"
export CHECK_DIR="$stage" REAL_FFMPEG="$(command -v ffmpeg)"
cat >"$tools/ffmpeg" <<'SH'
#!/bin/sh
last=
src=
take=
for arg in "$@"; do
    if [ "$take" = in ] && [ -z "$src" ]; then src=$arg; fi
    take=
    if [ "$arg" = -i ]; then take=in; fi
    last=$arg
done
case "$last" in
    */.terrikon-clip-*/clip.*)
        case "$src" in */A.mp4|*/first/"shared %2.mp4") key=A;; */B.mp4|*/second/"shared %2.mp4") key=B;; *) exit 87;; esac
        : >"$CHECK_DIR/$key.encoder"
        tries=0
        until [ -f "$CHECK_DIR/$key.release" ]; do
            tries=$((tries+1))
            [ "$tries" -lt 1200 ] || exit 23
            sleep .01
        done
        if [ -f "$CHECK_DIR/$key.fail" ]; then
            echo 'Controlled encoder failure' >&2
            exit 24
        fi
        ;;
esac
exec "$REAL_FFMPEG" "$@"
SH
chmod +x "$tools/ffmpeg"
fixture() {
    ffmpeg -v error -f lavfi -i "color=$2:size=384x216:rate=24:d=12" \
      -f lavfi -i "sine=$3:d=12" -c:v libx264 -g 24 -pix_fmt yuv420p -c:a aac -shortest "$1"
}
fixture "$stage/media/A.mp4" blue 440
fixture "$stage/media/B.mp4" red 880
if [ "$mode" = same-name ]; then
  mkdir -p "$stage/media/"{first,second}
  mv "$stage/media/A.mp4" "$stage/media/first/shared %2.mp4"
  mv "$stage/media/B.mp4" "$stage/media/second/shared %2.mp4"
  input_a="$stage/media/first/shared %2.mp4"; input_b="$stage/media/second/shared %2.mp4"
else
  input_a="$stage/media/A.mp4"; input_b="$stage/media/B.mp4"
fi
read -r port rc_port <<< "$(python3 - <<'PY'
import socket
with socket.socket() as a, socket.socket() as b:
    a.bind(("127.0.0.1",0))
    b.bind(("127.0.0.1",0))
    print(a.getsockname()[1],b.getsockname()[1])
PY
)"
export TERRIKON_AUTOMATION="$port" TERRIKON_AUTOMATION_TOKEN="$(openssl rand -hex 24)"
ulimit -c 0
"$b/bin/terrikon" --intf=qt --no-qt-privacy-ask --no-qt-system-tray --no-plugins-cache \
  --aout=adummy --vout=vdummy --qt-compositor="${QT_COMPOSITOR:-dummy}" --play-and-pause --no-video-title-show \
  --extraintf=rc --rc-host="127.0.0.1:$rc_port" -vv "$input_a" "$input_b" \
  >"$stage/player.log" 2>&1 &
app=$!
if ! python3 "$here/check_clip_origin.py" "$root" "$stage" "$port" "$rc_port" "$mode"; then
    tail -80 "$stage/player.log" >&2
    exit 1
fi
