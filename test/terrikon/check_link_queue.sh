#!/bin/sh
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
src=${RESOLVER_REPO:-$repo}
headers=${RESOLVER_HEADERS:-$src}
: "${VLC_BUILD:?set VLC_BUILD}"
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
export TERRIKON_YTDLP_WRAPPER="$scratch/yt-dlp-fixture"
cat >"$TERRIKON_YTDLP_WRAPPER" <<'PY'
#!/usr/bin/env python3
import json, os, sys, time
assert sys.argv[-2:] == ["--batch-file", "-"]
assert not any("example.invalid" in arg for arg in sys.argv[1:])
ident = sys.stdin.readline().strip()[-1]
assert not sys.stdin.read()
def log(line):
    fd = os.open(os.environ["QUEUE_LOG"], os.O_WRONLY | os.O_CREAT | os.O_APPEND, 0o600)
    os.write(fd, (line + "\n").encode())
    os.close(fd)
log("start " + ident)
time.sleep(0.35)
log("end " + ident)
print(json.dumps({"extractor": "fixture", "url": "https://example.invalid/video"}))
PY
chmod +x "$TERRIKON_YTDLP_WRAPPER"
current=
if grep -q 'std::function<bool()> current' "$src/modules/gui/qt/terrikon/link_resolver.hpp"; then current=-DWITH_CURRENT; fi
${CXX:-c++} -std=c++17 -fPIC -Wall -Wextra -Werror -Wno-unused-but-set-variable $current -DHAVE_CONFIG_H -I"$VLC_BUILD" -I"$src/modules/gui/qt" -I"$headers/modules/gui/qt" -I"$headers/modules/gui/qt/terrikon" -I"$headers/include" \
    ${QT_CFLAGS:-$(pkg-config --cflags Qt6Widgets)} "$src/modules/gui/qt/terrikon/link_resolver.cpp" "$repo/test/terrikon/link_queue.cpp" \
    ${QT_LIBS:-$(pkg-config --libs Qt6Widgets)} -o "$scratch/check"
"$scratch/check"
