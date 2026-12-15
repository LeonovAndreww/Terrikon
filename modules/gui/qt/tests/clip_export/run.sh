#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
set -euo pipefail
probe=$(realpath -e -- "${1:?Need export test executable}")
faults=$(realpath -e -- "${2:?Need test fault library}")
export REAL_FFMPEG=${3:?Need system ffmpeg}
shift 3
if [ "${1:-}" = volume ]; then
    if ! command -v unshare >/dev/null ||
       ! unshare --user --map-root-user --mount --propagation private -- true 2>/dev/null; then
        echo "Private user/mount namespaces are unavailable."
        exit 77
    fi
    exec unshare --user --map-root-user --mount --propagation private -- \
        bash "$0" "$probe" "$faults" "$REAL_FFMPEG" private-volume
fi
if ! "$REAL_FFMPEG" -hide_banner -encoders 2>/dev/null | grep ' libx264 ' >/dev/null; then
    echo "The fixture needs FFmpeg built with libx264."
    exit 77
fi
t=$(mktemp -d /tmp/terrikon-export.XXXXXXXX)
private_volume=
cleanup() {
    if [ -n "$private_volume" ]; then umount -- "$private_volume" || return; fi
    rm -rf -- "$t"
}
trap cleanup EXIT
cp -- "$faults" "$t/faults.so"
faults="$t/faults.so"
mkdir "$t"/{run,fixture,tmp}
export TMPDIR="$t/tmp"
chmod 700 "$t/run"
export LC_ALL=C.UTF-8
export XDG_RUNTIME_DIR="$t/run" XDG_DATA_HOME="$t/data" XDG_CACHE_HOME="$t/cache" QT_QPA_PLATFORM=offscreen
mkdir -p "$XDG_DATA_HOME/terrikon/tools"
cat > "$XDG_DATA_HOME/terrikon/tools/ffmpeg" <<'SH'
#!/bin/bash
set -euo pipefail
if [ "${2:-}" = -encoders ]; then exec "$REAL_FFMPEG" "$@"; fi
case "${!#}" in "$CLIP_TEST_ROOT"/.terrikon-clip-*/clip.*) ;; *) exec "$REAL_FFMPEG" "$@";; esac
touch "$CLIP_TEST_ROOT/encoder-started"
case "$CLIP_TEST_MODE" in
    # Flush early data so Qt can cancel during the real, paced encode.
    cancel) exec "$REAL_FFMPEG" -re "${@:1:$#-1}" -flush_packets 1 "${!#}" ;;
    cancel-exited)
        "$REAL_FFMPEG" "$@"
        printf '%s\n' "$$" > "$CLIP_TEST_ROOT/encoder-ready.tmp"
        mv -- "$CLIP_TEST_ROOT/encoder-ready.tmp" "$CLIP_TEST_ROOT/encoder-ready"
        for i in {1..400}; do
            if [ -f "$CLIP_TEST_ROOT/allow-encoder-exit" ]; then exit 0; fi
            sleep 0.01
        done
        exit 22
        ;;
    empty) : > "${!#}" ;;
    encoder|publish|occupied)
        "$REAL_FFMPEG" "$@"
        touch "$CLIP_TEST_ROOT/encoder-ok"
        if [ "$CLIP_TEST_MODE" = encoder ]; then
            echo "Test encoder failure after complete staging" >&2
            exit 19
        fi
        ;;
    *) exec "$REAL_FFMPEG" "$@" ;;
esac
SH
chmod +x "$XDG_DATA_HOME/terrikon/tools/ffmpeg"
"$REAL_FFMPEG" -nostdin -v error -f lavfi -i testsrc2=s=640x360:r=30:d=4 \
  -f lavfi -i sine=frequency=440:duration=4 -c:v libx264 -threads 2 -preset ultrafast \
  -pix_fmt yuv420p -c:a aac -shortest "$t/fixture/input.mp4"
"$REAL_FFMPEG" -nostdin -v error -f lavfi -i color=s=160x90:r=25:d=3 \
  -f lavfi -i sine=frequency=880:duration=3 -c:v libx264 -threads 2 -c:a aac \
  -shortest "$t/fixture/prior.mkv"
if [ "$#" = 0 ]; then set -- publish occupied encoder cancel cancel-exited empty same symlink sibling; fi
ulimit -c 0
for mode in "$@"; do
  case "$mode" in
      same|symlink|empty|sibling|cancel|cancel-exited|encoder|occupied|publish|full|private-volume) ;;
      *) echo "Unknown export test mode: $mode" >&2; exit 2 ;;
  esac
  if [ "$mode" = full ] && { [ ! -c /dev/full ] || [ ! -w /dev/full ]; }; then
    echo "/dev/full unavailable: the separate volume test can still run."
    exit 77
  fi
  root="$t/$mode (fixture)"
  mkdir "$root"
  if [ "$mode" = private-volume ]; then
    mode=volume
    [ "$(id -u)" = 0 ] || exit 77
    if ! mount -t tmpfs -o size=512k,nr_inodes=64,nosuid,nodev,noexec tmpfs "$root"; then
        echo "The private tmpfs could not be mounted."
        exit 77
    fi
    private_volume="$root"
    ln -s "$t/fixture/input.mp4" "$root/input.mp4"
    cp "$t/fixture/prior.mkv" "$root/"
    dd if=/dev/zero of="$root/ballast" bs=1024 count=416 status=none
    df -B1 --output=fstype,size,used,avail "$root"
  else
    cp "$t/fixture/"* "$root/"
  fi
  if [ "$mode" = occupied ]; then
    for n in $(seq 2 100); do ln "$root/prior.mkv" "$root/prior_$n.mkv"; done
  elif [ "$mode" = symlink ]; then
    ln -s input.mp4 "$root/source-link.mp4"
  fi
  touch "$root/.clip-test-fixture"
  CLIP_TEST_ROOT="$root" CLIP_TEST_MODE="$mode" LD_PRELOAD="${LD_PRELOAD:+$LD_PRELOAD:}$faults" "$probe" "$root" "$mode"
  result=recovered.mkv
  if [ "$mode" = sibling ]; then result=prior_2.mkv; fi
  "$REAL_FFMPEG" -nostdin -v error -xerror -i "$root/$result" -map 0:v:0 -map 0:a:0 -f null -
  hz=$("$REAL_FFMPEG" -nostdin -v error -xerror -ss 0.4 -i "$root/$result" \
      -t 0.4 -map 0:a:0 -ac 1 -ar 8000 -f s16le - | python3 -c 'import array,sys
a=array.array("h"); a.frombytes(sys.stdin.buffer.read())
if sys.byteorder != "little": a.byteswap()
assert len(a) > 1600
print(round(sum(x <= 0 < y for x,y in zip(a,a[1:]))*8000/len(a)))')
  (( hz >= 432 && hz <= 448 ))
  printf '%s: %s independently decoded and measured %s Hz (not old 880 Hz)\n' "$mode" "$result" "$hz"
  if [ "$mode" = volume ]; then
    df -B1 --output=fstype,size,used,avail "$root"
    umount -- "$root"
    private_volume=
  fi
done
