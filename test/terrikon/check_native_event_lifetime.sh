#!/bin/sh
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
${CXX:-c++} -std=c++17 -fPIC -Wall -Wextra -Werror -I"$repo/modules/gui/qt" \
    ${QT_CFLAGS:-$(pkg-config --cflags Qt6Gui)} "$repo/test/terrikon/native_event_lifetime.cpp" \
    ${QT_LIBS:-$(pkg-config --libs Qt6Gui)} -o "$scratch/native-event-lifetime"
export QT_QPA_PLATFORM=${QT_QPA_PLATFORM:-offscreen}
if "$scratch/native-event-lifetime" --late-unregister >"$scratch/negative.log" 2>&1; then
    echo "The lifecycle test did not catch late unregistration" >&2
    exit 1
fi
grep -q 'A native filter was invoked during model teardown.' "$scratch/negative.log"
"$scratch/native-event-lifetime"
