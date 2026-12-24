#!/bin/sh
# Use a VLC Meson build with file, wav, araw, adummy, and console_logger.
set -eu
build=$(CDPATH= cd -- "${1:?Pass a completed VLC Meson build}" && pwd)
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
src=${AUTOPLAY_REPO:-$repo}
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
legacy=
if ! grep -q "bool policyEnabled" "$src/modules/gui/qt/terrikon/autoplay_policy.hpp"; then
    legacy=-DLEGACY_AUTOPLAY_POLICY
fi
${CXX:-c++} -std=c++17 -fPIC -shared -DVLC_DYNAMIC_PLUGIN $legacy \
    -DMODULE_NAME=fixture '-DMODULE_STRING="fixture"' \
    -I"$build" -I"$src/include" -I"$src/modules/gui/qt" \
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
# Opt-out restores the ordinary VLC EOF but does not change explicit
# stopped actions or play-and-pause. Reload while playing must also clear
# a previously installed automatic pause.
run policy-off 124 --no-qt-autoplay-policy
run policy-off-explicit 124 --no-qt-autoplay-policy --play-and-pause
run policy-off-exit 0 --no-qt-autoplay-policy --play-and-exit
TERRIKON_TEST_AUTOPLAY_OFF=1 run policy-live-off 124
TERRIKON_TEST_AUTOPLAY_REENABLE=1 run policy-live-on 124 --no-qt-autoplay-policy
TERRIKON_TEST_AUTOPLAY_OFF_AT_EOF=1 run policy-held-off 124
TERRIKON_TEST_AUTOPLAY_SWITCH_OFF=1 run switch-off 124 "$scratch/sample.wav"
TERRIKON_TEST_AUTOPLAY_SWITCH_OFF=1 run switch-ignored 124 --no-qt-autoplay-policy "$scratch/sample.wav"
for scenario in policy-off policy-off-exit policy-live-off switch-ignored; do
    check "$scenario" grep -q 'fixture: stopped' "$scratch/$scenario.log"
    check "$scenario" test "$(grep -c 'fixture: paused' "$scratch/$scenario.log" || :)" -eq 0
done
for scenario in policy-off-explicit policy-live-on policy-held-off switch-off; do
    check "$scenario" grep -q 'fixture: paused' "$scratch/$scenario.log"
done
check policy-held-off test "$(grep -c 'fixture: playing' "$scratch/policy-held-off.log")" -eq 1
check policy-held-off test "$(grep -c 'fixture: stopped' "$scratch/policy-held-off.log" || :)" -eq 0
check switch-off test "$(grep -c 'using demux module "wav"' "$scratch/switch-off.log")" -eq 1
check switch-ignored test "$(grep -c 'using demux module "wav"' "$scratch/switch-ignored.log")" -eq 2
mkdir "$scratch/autoplay-preferences"
TERRIKON_TEST_PROFILE="--config=$scratch/autoplay-preferences/vlcrc" TERRIKON_TEST_SAVE_AUTOPLAY_OFF=1 run policy-save 0 --play-and-exit
TERRIKON_TEST_PROFILE="--config=$scratch/autoplay-preferences/vlcrc" run policy-persisted 124
TERRIKON_TEST_PROFILE="--config=$scratch/autoplay-preferences/vlcrc" run policy-cli-wins 124 --qt-autoplay-policy
grep -q '^qt-autoplay-policy=0$' "$scratch/autoplay-preferences/vlcrc"
check policy-persisted grep -q 'fixture: stopped' "$scratch/policy-persisted.log"
check policy-persisted test "$(grep -c 'fixture: paused' "$scratch/policy-persisted.log" || :)" -eq 0
check policy-cli-wins grep -q 'fixture: paused' "$scratch/policy-cli-wins.log"
printf 'exit, stop, menu action, hold, Repeat One, Loop, autoplay opt-out and reload: OK\n'
