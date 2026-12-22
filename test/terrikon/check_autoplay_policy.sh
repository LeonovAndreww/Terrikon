#!/bin/sh
# Use a VLC Meson build with file, wav, araw, adummy, and console_logger.
set -eu
build=$(CDPATH= cd -- "${1:?Pass a completed VLC Meson build}" && pwd)
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
${CXX:-c++} -std=c++17 -fPIC -shared -DVLC_DYNAMIC_PLUGIN \
    -DMODULE_NAME=fixture '-DMODULE_STRING="fixture"' \
    -I"$build" -I"$repo/include" -I"$repo/modules/gui/qt" \
    "$repo/test/terrikon/autoplay_fixture.cpp" -L"$build/src" -lvlccore \
    -o "$scratch/libfixture_plugin.so"
python3 - "$scratch/sample.wav" <<'PY'
import sys
import wave
with wave.open(sys.argv[1], "wb") as audio:
    audio.setparams((1, 2, 8000, 0, "NONE", "not compressed"))
    audio.writeframes(bytes(8000))
PY
export VLC_PLUGIN_PATH="$scratch:$build/modules"
run()
{
    name=$1; want=$2; shift 2
    ret=0
    timeout 3 "$build/bin/terrikon" "${TERRIKON_TEST_PROFILE:---ignore-config}" --no-auto-preparse \
        --no-media-library --intf=fixture --aout=adummy --verbose=2 \
        "$@" "$scratch/sample.wav" >"$scratch/$name.log" 2>&1 || ret=$?
    if [ "$ret" != "$want" ] || ! grep -q 'fixture: playing' "$scratch/$name.log"; then
        cat "$scratch/$name.log" >&2
        return 1
    fi
}
run exit 0 --play-and-exit
run exit-explicit 0 --play-and-exit --play-and-pause
run stop 124 --play-and-stop "$scratch/sample.wav"
TERRIKON_TEST_MENU_EXIT=1 run menu-exit 0
run hold 124
run repeat 124 --repeat
run loop 124 --loop
check()
{
    scenario=$1; shift
    if ! "$@"; then
        cat "$scratch/$scenario.log" >&2
        return 1
    fi
}
check hold grep -q 'fixture: paused' "$scratch/hold.log"
for scenario in exit exit-explicit stop menu-exit; do
    check "$scenario" grep -q 'fixture: stopped' "$scratch/$scenario.log"
    check "$scenario" test "$(grep -c 'fixture: paused' "$scratch/$scenario.log" || :)" -eq 0
done
check stop test "$(grep -c 'using demux module "wav"' "$scratch/stop.log")" -eq 1
for scenario in repeat loop; do
    check "$scenario" test "$(grep -c 'using demux module "wav"' "$scratch/$scenario.log")" -gt 1
    check "$scenario" test "$(grep -c 'fixture: paused' "$scratch/$scenario.log" || :)" -eq 0
done
TERRIKON_TEST_FOLDER=1 run folder-exit 0 --play-and-exit
TERRIKON_TEST_FOLDER=1 run folder-stop 124 --play-and-stop
TERRIKON_TEST_FOLDER=1 TERRIKON_TEST_FOLDER_STOP_BEFORE_INSERT=1 run folder-late-stop 124
TERRIKON_TEST_FOLDER=1 run folder-continue 124
for scenario in folder-exit folder-stop folder-late-stop; do
    check "$scenario" test "$(grep -c 'using demux module "wav"' "$scratch/$scenario.log")" -eq 1
    check "$scenario" test "$(grep -c 'fixture: included neighbouring media' "$scratch/$scenario.log" || :)" -eq 0
done
check folder-continue grep -q 'fixture: included neighbouring media' "$scratch/folder-continue.log"
check folder-continue test "$(grep -c 'using demux module "wav"' "$scratch/folder-continue.log")" -eq 2
TERRIKON_TEST_FOLDER=1 run folder-disabled 124 --no-qt-queue-folder-neighbors
TERRIKON_TEST_FOLDER=1 TERRIKON_TEST_FOLDER_OFF_ON=1 run folder-invalidated 124
mkdir "$scratch/preferences"
TERRIKON_TEST_PROFILE="--config=$scratch/preferences/vlcrc" TERRIKON_TEST_SAVE_FOLDER_OFF=1 run folder-save 0 --play-and-exit
TERRIKON_TEST_PROFILE="--config=$scratch/preferences/vlcrc" TERRIKON_TEST_FOLDER=1 run folder-persisted 124
grep -q '^qt-queue-folder-neighbors=0$' "$scratch/preferences/vlcrc"
for scenario in folder-disabled folder-invalidated folder-persisted; do
    check "$scenario" test "$(grep -c 'using demux module "wav"' "$scratch/$scenario.log")" -eq 1
    check "$scenario" test "$(grep -c 'fixture: included neighbouring media' "$scratch/$scenario.log" || :)" -eq 0
done
printf 'exit, stop, menu action, hold, Repeat One and Loop: OK\n'
