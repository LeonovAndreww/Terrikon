#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
set -eu

if [ "$#" -lt 2 ]; then
    echo "usage: $0 QT_PREFIX BUILD_DIR [cmake configure options ...]" >&2
    exit 2
fi
prefix=$1
out=$2
shift 2
source=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
"${CMAKE:-cmake}" -S "$source" -B "$out" -DPROBE_QT_PREFIX="$prefix" "$@"
"${CMAKE:-cmake}" --build "$out" --config Release
