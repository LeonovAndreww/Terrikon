#!/usr/bin/env bash
# Exercise ICD name recognition and the real vout candidate matcher on Linux.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
"${CC:-cc}" -std=gnu11 -D_GNU_SOURCE -ffunction-sections -fdata-sections \
    -I"$repo/include" -I"$repo/src" "$repo/test/terrikon/win7_vout_policy.c" \
    "$repo/src/modules/modules.c" -Wl,--gc-sections -o "$scratch/test"
"$scratch/test"
