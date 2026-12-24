#!/bin/sh
# Files and starts are handed to a running Terrikon only, never to VLC, and
# are not lost when it does not accept them. Uses a private session bus.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
src=${SINGLE_INSTANCE_REPO:-$repo}
: "${VLC_BUILD:?set VLC_BUILD to a build directory with config.h}"

# The module and the core must agree on the name
module=$(sed -n 's/^#define DBUS_MPRIS_BUS_NAME *//p' "$src/modules/control/dbus/dbus.c")
core=$(sed -n 's/^# define MPRIS_BUS_NAME *//p' "$src/src/posix/specific.c")
test -n "$core" && test "$module" = "$core"

scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
mkdir -p "$scratch/test/terrikon"
cp "$repo/test/terrikon/single_instance.c" "$scratch/test/terrikon/"
ln -s "$src/src" "$scratch/src"
${CC:-cc} -std=gnu17 -Wall -Wextra -Werror -DHAVE_CONFIG_H -DHAVE_DBUS=1 \
    -I"$VLC_BUILD" -I"$src/include" -I"$src/src" \
    ${DBUS_CFLAGS:-$(pkg-config --cflags dbus-1)} \
    -c "$scratch/test/terrikon/single_instance.c" -o "$scratch/check.o"
${CC:-cc} "$scratch/check.o" -L"$VLC_BUILD/src/.libs" -L"$VLC_BUILD/src" -lvlccore \
    -Wl,-rpath,"$VLC_BUILD/src/.libs:$VLC_BUILD/src" \
    ${DBUS_LIBS:-$(pkg-config --libs dbus-1)} -o "$scratch/check"
[ -z "${SINGLE_INSTANCE_KEEP:-}" ] || cp "$scratch/check" "$SINGLE_INSTANCE_KEEP"
sh "$repo/test/terrikon/single_instance_cases.sh" "$scratch/check"
