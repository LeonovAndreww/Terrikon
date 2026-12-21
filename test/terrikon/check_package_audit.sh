#!/bin/sh
# Requires GNU binutils with PE x64 support and Python pefile.
set -eu
root=$(CDPATH='' cd -- "$(dirname -- "$0")/../.." && pwd)
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT HUP INT TERM
cd "$dir"
mkdir package system empty-os
printf '.text\n.global chosen\nchosen: ret\n' > export.s
as --64 export.s -o export.o
objcopy -O pe-x86-64 export.o export.obj
printf 'LIBRARY chosen.dll\nEXPORTS\n chosen @2\n forward=target.other\n no_name=chosen @9 NONAME\n' > chosen.def
printf 'LIBRARY target.dll\nEXPORTS\n other=chosen\n' > target.def
ld -mi386pep --dll --entry 0 --out-implib import.a -o system/chosen.dll export.obj chosen.def
ld -mi386pep --dll --entry 0 -o system/target.dll export.obj target.def
printf '.text\n.global start\nstart: ret\n.data\n.quad __imp_chosen, __imp_forward, __imp_no_name\n' > import.s
as --64 import.s -o import.o
objcopy -O pe-x86-64 import.o import.obj
ld -mi386pep --entry start -o package/terrikon.exe import.obj import.a
audit=$root/extras/package/win32/audit-package.py
python3 "$audit" package --profile legacy --system-dir system --json names.json
python3 "$audit" package --profile normal --json unverified.json
if python3 "$audit" package --profile normal --system-dir empty-os --json missing.json; then
    echo 'A missing required DLL was reported as a pass' >&2
    exit 1
fi
if python3 "$audit" package --profile normal --machine x86 --system-dir system --json arch.json; then
    echo 'A machine mismatch was reported as a pass' >&2
    exit 1
fi
python3 - <<'PY'
from pathlib import Path
import json

def load(name):
    return json.loads(Path(name + ".json").read_text())

ok = load("names")
assert ok["counts"] == {"ok": 3}, ok
symbols = {entry["symbol"]: entry for entry in ok["images"][0]["imports"][0]["symbols"]}
assert set(symbols) == {"chosen", "forward", 9}, symbols
assert "forward target.other" in symbols["forward"]["detail"], symbols
assert load("unverified")["counts"] == {"unverified": 3}
assert load("missing")["counts"] == {"error": 3}
assert load("arch")["counts"]["error"] == 1
PY
