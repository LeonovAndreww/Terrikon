#!/bin/sh
# The cases of check_single_instance.sh; needs dbus-run-session.
set -eu
if [ "${1:-}" != --in-session ]; then
    exec dbus-run-session -- sh "$0" --in-session "$1"
fi
check=$2
scratch=$(mktemp -d)
server=
trap '[ -z "$server" ] || kill "$server" 2>/dev/null || :; rm -rf "$scratch"' EXIT HUP INT TERM

# run LABEL OWNER ok|refuse|hang EXPECTED_STATUS EXPECTED_REQUESTS [FILES]
run()
{
    label=$1 owner=$2 mode=$3 status=$4 requests=$5
    shift 5
    "$check" serve "$owner" "$mode" >"$scratch/log" &
    server=$!
    tries=0
    until grep -q ready "$scratch/log"; do
        tries=$((tries + 1))
        [ "$tries" -lt 100 ] || { echo "no server"; exit 1; }
        sleep 0.05
    done
    got=0
    timeout 12 "$check" start "$@" 2>"$scratch/errors" || got=$?
    kill "$server"
    wait "$server" 2>/dev/null || :
    server=
    log=$(sed 1d "$scratch/log" | tr '\n' ';')
    if [ "$got" != "$status" ] || [ "$log" != "$requests" ]; then
        echo "FAILED: $label: status $got, requests '$log'"
        cat "$scratch/errors"
        exit 1
    fi
    echo "ok: $label"
}
ours=org.mpris.MediaPlayer2.terrikon
vlc=org.mpris.MediaPlayer2.vlc
run "VLC running, a file" $vlc ok 42 "" file:///a.mkv
run "VLC running, no file" $vlc ok 42 ""
run "Terrikon running, files" $ours ok 0 \
    "AddTrack file:///a.mkv;AddTrack file:///b%20c.mkv;" file:///a.mkv "/b c.mkv"
run "Terrikon running, no file" $ours ok 0 "Raise ;"
run "Terrikon refuses a file" $ours refuse 42 "AddTrack file:///a.mkv;" file:///a.mkv
run "Terrikon refuses to show" $ours refuse 42 "Raise ;"
run "Terrikon hangs, a file" $ours hang 42 "AddTrack file:///a.mkv;" file:///a.mkv
