#!/bin/sh
# Real resolver + yt-dlp format selection; synthetic JSON, no requests.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
src=${RESOLVER_REPO:-$repo}
qt="$src/modules/gui/qt"
headers=${RESOLVER_HEADERS:-$src}
playlist=
if grep -q 'QVector<ResolvedMedia> playlist' "$qt/terrikon/link_resolver.hpp"; then playlist=-DWITH_PLAYLIST; fi
if grep -q skippedPlaylistEntries "$qt/terrikon/link_resolver.hpp"; then playlist="$playlist -DWITH_PARTIAL_PLAYLIST"; fi
if grep -q lazyPlaylists "$qt/terrikon/link_resolver.hpp"; then playlist="$playlist -DWITH_LAZY_PLAYLIST"; fi
: "${VLC_BUILD:?set VLC_BUILD to the local VLC build directory}"
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
trap 'exit 130' HUP INT TERM
export TERRIKON_YTDLP_WRAPPER="$scratch/yt-dlp-fixture"
printf '#!/bin/sh\nexec python3 "%s" "$@"\n' \
    "$repo/test/terrikon/link_resolution_fixture.py" >"$TERRIKON_YTDLP_WRAPPER"
chmod +x "$TERRIKON_YTDLP_WRAPPER"
${CXX:-c++} -std=c++17 -fPIC -Wall -Wextra -Werror -DHAVE_CONFIG_H $playlist -I"$VLC_BUILD" -I"$qt" -I"$headers/modules/gui/qt" -I"$headers/modules/gui/qt/terrikon" -I"$headers/include" \
    ${QT_CFLAGS:-$(pkg-config --cflags Qt6Widgets)} \
    "$qt/terrikon/link_resolver.cpp" "$repo/test/terrikon/link_resolution.cpp" \
    ${QT_LIBS:-$(pkg-config --libs Qt6Widgets)} -o "$scratch/check"
TERRIKON_RESOLUTION_CASE=stdin-credentials "$scratch/check" stream combined
TERRIKON_RESOLUTION_CASE=missing-tool "$scratch/check" unused missing-tool
TERRIKON_RESOLUTION_CASE=extractor-error "$scratch/check" unused extractor-error
TERRIKON_RESOLUTION_CASE=playlist "$scratch/check" unused playlist
TERRIKON_RESOLUTION_CASE=incomplete-playlist "$scratch/check" unused partial-one
TERRIKON_RESOLUTION_CASE=omitted-playlist "$scratch/check" unused partial-two
TERRIKON_RESOLUTION_CASE=nonzero-playlist "$scratch/check" unused partial-one
TERRIKON_RESOLUTION_CASE=empty-playlist "$scratch/check" unused playlist-failed
TERRIKON_RESOLUTION_CASE=oversize-playlist "$scratch/check" unused playlist-failed
TERRIKON_RESOLUTION_CASE=oversize-entries "$scratch/check" unused playlist-failed
TERRIKON_RESOLUTION_CASE=truncated-playlist "$scratch/check" unused playlist-failed
TERRIKON_RESOLUTION_CASE=nonzero-single "$scratch/check" unused playlist-failed
TERRIKON_RESOLUTION_CASE=generic-embedded "$scratch/check" stream combined
TERRIKON_RESOLUTION_CASE=generic "$scratch/check" unused passthrough
TERRIKON_RESOLUTION_CASE=generic-key "$scratch/check" unused passthrough
TERRIKON_RESOLUTION_CASE=generic-hls "$scratch/check" variant.m3u8 combined
TERRIKON_RESOLUTION_CASE=generic-direct-hls "$scratch/check" unused passthrough
TERRIKON_RESOLUTION_CASE=generic-redirect-hls "$scratch/check" unused passthrough
TERRIKON_RESOLUTION_CASE=generic-page-hls "$scratch/check" variant.m3u8 combined
TERRIKON_RESOLUTION_CASE=generic-query "$scratch/check" 'fixture?quality=1' combined
TERRIKON_RESOLUTION_CASE=generic-split "$scratch/check" stream split
TERRIKON_RESOLUTION_CASE=supported "$scratch/check" stream combined
if grep -q lazyPlaylists "$qt/terrikon/link_resolver.hpp"; then
    export TERRIKON_LAZY_CALLS="$scratch/lazy-calls"
    TERRIKON_RESOLUTION_CASE=lazy30 "$scratch/check" unused lazy30
    TERRIKON_RESOLUTION_CASE=lazy-delegated "$scratch/check" stream combined
    test "$(cat "$TERRIKON_LAZY_CALLS")" = "$(printf 'flat\nfull')"
    TERRIKON_RESOLUTION_CASE=lazy-unsupported "$scratch/check" unused playlist
fi
if [ "${1:-}" = --fixture-only ]; then
    exit 0
fi
: "${TERRIKON_YTDLP:=$(command -v yt-dlp)}"
export TERRIKON_YTDLP
TERRIKON_RESOLUTION_CASE=landscape "$scratch/check" l1080 split
TERRIKON_RESOLUTION_CASE=combined "$scratch/check" c1080 combined
TERRIKON_RESOLUTION_CASE=only "$scratch/check" one combined
TERRIKON_RESOLUTION_CASE=vertical "$scratch/check" v1080 split
TERRIKON_RESOLUTION_CASE=over "$scratch/check" small combined

if grep -q lazyPlaylists "$qt/terrikon/link_resolver.hpp"; then
    python3 "$repo/test/terrikon/check_lazy_playlist.py" "$scratch/check" "$TERRIKON_YTDLP"
fi
