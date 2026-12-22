#!/bin/sh
# Verify the Qt Quick modal/alert layout independently of a Win32 driver.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
qt="$repo/modules/gui/qt"
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
moc=${MOC:-$(pkg-config --variable=libexecdir Qt6Core)/moc}
cflags=${QT_CFLAGS:-$(pkg-config --cflags Qt6Quick Qt6Qml)}
libs=${QT_LIBS:-$(pkg-config --libs Qt6Quick Qt6Qml)}
"$moc" $cflags "$repo/test/terrikon/native_video_dialogs.cpp" -o "$scratch/native_video_dialogs.moc"
${CXX:-c++} -std=c++17 -Wall -Wextra -Werror -fPIC -I"$qt" -I"$scratch" \
    $cflags "$repo/test/terrikon/native_video_dialogs.cpp" $libs -o "$scratch/test"
QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software "$scratch/test" \
    "$qt/dialogs/dialogs/qml/NativeVideoModalBlocker.qml" \
    "$qt/maininterface/qml/NativeVideoErrorStrip.qml" \
    "$qt/dialogs/dialogs/qml/Dialogs.qml"
