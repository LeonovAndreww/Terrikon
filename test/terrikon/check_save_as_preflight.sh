#!/usr/bin/env bash
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
b=$(cd "${1:?Qt-enabled Meson build required}" && pwd)
shift
s=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["directories"]["source"])' "$b/meson-info/meson-info.json")
t=$(mktemp -d)
cleanup() {
    for pidfile in "$t"/*/*.probe-pid; do
        [ -f "$pidfile" ] || continue
        touch "${pidfile%.probe-pid}.release"
    done
    rm -rf -- "$t"
}
trap cleanup EXIT
obj="$b/modules/libqt_plugin.so.p"
mkdir -p "$t"/{tools,run,fixtures,temp}
chmod 700 "$t/run"
c++ -std=c++17 -fPIC -Wall -Wextra -Werror -I"$s/modules/gui/qt" \
  $(pkg-config --cflags Qt6Widgets) "$here/save_as_preflight.cpp" \
  "$obj/gui_qt_terrikon_media_tools.cpp.o" "$obj/meson-generated_moc_media_tools.cpp.o" \
  "$obj/gui_qt_terrikon_components.cpp.o" "$obj/meson-generated_moc_components.cpp.o" \
  -L"$b/src" -lvlccore $(pkg-config --libs Qt6Widgets) -ldl -pthread -o "$t/probe"
export REAL_FFPROBE="$(command -v ffprobe)"
cat > "$t/tools/ffprobe" <<'SH'
#!/bin/sh
for input in "$@"; do :; done
case "$input" in
  */a.mp4|*/b.mkv|*/c.mp4)
    printf "%s\n" "$$" > "$input.probe-pid"
    touch "$input.ready"
    i=0
    until [ -f "$input.release" ]; do
        i=$((i+1))
        [ "$i" -lt 500 ] || exit 31
        sleep .01
    done
    ;;
esac
exec "$REAL_FFPROBE" "$@"
SH
chmod +x "$t/tools/ffprobe"
export REAL_FFMPEG="$(command -v ffmpeg)"
cat >"$t/tools/ffmpeg" <<'SH'
#!/bin/sh
if [ "${PROBE_CASE:-}" = path-only ] && [ "${2:-}" = "-encoders" ]; then
    touch "$PROBE_DIR/encoders.ready"
    polls=0
    until [ -f "$PROBE_DIR/encoders.release" ]; do
        polls=$((polls+1))
        if [ "$polls" -ge 350 ]; then
            touch "$PROBE_DIR/encoders.forced-timeout"
            exit 24
        fi
        sleep .01
    done
fi
exec "$REAL_FFMPEG" "$@"
SH
chmod +x "$t/tools/ffmpeg"
ffmpeg -v error -f lavfi -i color=blue:size=160x90:rate=24:d=2 -f lavfi -i sine=440:d=2 \
    -c:v libx264 -g 24 -pix_fmt yuv420p -c:a aac "$t/fixtures/a.mp4"
cp "$t/fixtures/a.mp4" "$t/fixtures/c.mp4"
ffmpeg -v error -f lavfi -i color=red:size=160x90:rate=24:d=2 -f lavfi -i sine=880:d=2 \
    -c:v libvpx -c:a pcm_s16le "$t/fixtures/b.mkv"
export TMPDIR="$t/temp" QT_QPA_PLATFORM=offscreen XDG_DATA_HOME="$t/data" XDG_CACHE_HOME="$t/cache" XDG_RUNTIME_DIR="$t/run"
export LD_LIBRARY_PATH="$b/src${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
if [ "$#" -eq 0 ]; then set -- heartbeat snapshot latest revalidate window window-during-probe timeout-control destroy-open-chooser path-only invalid-source launch-failure close-pending; fi
ulimit -c 0
for case in "$@"; do
    mkdir "$t/$case"
    cp "$t/fixtures/"* "$t/$case/"
    if [ "$case" = launch-failure ]; then
        cp "$t/tools/ffprobe" "$t/tools/ffprobe.real"
        printf '#!/no/such/program/terrikon-probe\n' >"$t/tools/ffprobe.bad"
        chmod +x "$t/tools/ffprobe.bad"
        mv "$t/tools/ffprobe.bad" "$t/tools/ffprobe"
    fi
    PROBE_CASE="$case" PROBE_DIR="$t/$case" "$t/probe" "$t/$case" "$case"
    if [ "$case" = launch-failure ]; then
        test ! -e "$t/tools/ffprobe.real"
    elif [ "$case" = close-pending ]; then
        pid=$(cat "$t/$case/a.mp4.probe-pid")
        if kill -0 "$pid" 2>/dev/null; then
            touch "$t/$case/a.mp4.release"
            echo "Save As FFprobe survived owner/application shutdown" >&2
            exit 1
        fi
        echo "Save As FFprobe was reaped at shutdown"
    elif [ "$case" = snapshot ]; then
        ffmpeg -v error -i "$t/$case/chosen with spaces.mp4" -map 0:v:0 -map 0:a:0 -f null -
    fi
done
