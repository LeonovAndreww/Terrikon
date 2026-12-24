#!/usr/bin/env python3
"""Exercise real player seek decisions against a stopped/full control queue."""
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def function(name, symbol):
    data = (ROOT / "src/player" / name).read_text()
    start = re.search(r"(?m)^(?:static )?(?:void|bool)\n" + symbol + r"\(", data).start()
    begin = data.index("{", start)
    end, depth = begin, 1
    while depth:
        end += 1
        depth += (data[end] == "{") - (data[end] == "}")
    return data[start:end + 1]


C = r"""
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>

#define VLC_PLAYER_CAP_SEEK 1
#define VLC_TICK_INVALID (-1)
#define VLC_TICK_0 0
#define VLC_SUCCESS 0
#define INPUT_CONTROL_SET_POSITION 1
#define INPUT_CONTROL_SET_TIME 2

typedef long long vlc_tick_t;
enum vlc_player_seek_speed { VLC_PLAYER_SEEK_PRECISE, VLC_PLAYER_SEEK_FAST };
enum vlc_player_whence { VLC_PLAYER_WHENCE_ABSOLUTE, VLC_PLAYER_WHENCE_RELATIVE };
typedef struct {
    struct { double f_val; bool b_fast_seek; } pos;
    struct { vlc_tick_t i_val; bool b_fast_seek; } time;
} input_control_param_t;
typedef struct Player {
    struct vlc_player_input *input;
    int wakes, updates, restores, seeks;
    bool reject;
} vlc_player_t;
struct vlc_player_input {
    vlc_player_t *player, *thread;
    bool eof_held, eof_released, paused_at_eof, stepped_back_from_eof, recording;
    unsigned capabilities;
};
static void vlc_player_assert_seek_params(enum vlc_player_seek_speed speed,
                                         enum vlc_player_whence whence)
{ (void)speed; (void)whence; }
static struct vlc_player_input *vlc_player_get_input_locked(vlc_player_t *p)
{ return p->input; }
static void vlc_player_SetPause(vlc_player_t *p, bool pause)
{ assert(!pause); ++p->wakes; }
static void vlc_player_UpdateTimerSeekState(vlc_player_t *p, vlc_tick_t t, double pos)
{ (void)t; (void)pos; ++p->updates; }
static vlc_tick_t vlc_tick_now(void) { return 0; }
static vlc_tick_t vlc_player_input_GetTime(struct vlc_player_input *i, bool a, vlc_tick_t t)
{ (void)i; (void)a; (void)t; return 0; }
static double vlc_player_input_GetPos(struct vlc_player_input *i, bool a, vlc_tick_t t)
{ (void)i; (void)a; (void)t; return 0; }
static void vlc_player_osd_Position(vlc_player_t *p, struct vlc_player_input *in,
                                   vlc_tick_t time, double pos)
{ (void)p; (void)in; (void)time; (void)pos; }
static int input_ControlPush(vlc_player_t *thread, int type, const input_control_param_t *param)
{ (void)type; (void)param; ++thread->seeks; return thread->reject ? -1 : 0; }
static void vlc_player_input_RestoreMlStates(struct vlc_player_input *in, bool force)
{ assert(in && force); ++in->player->restores; }
"""

TEST = r"""
int main(void)
{
    vlc_player_t p = {.reject = true};
    struct vlc_player_input in = {
        .player = &p, .thread = &p, .eof_held = true, .paused_at_eof = true,
        .capabilities = VLC_PLAYER_CAP_SEEK,
    };
    p.input = &in;
    vlc_player_SeekByTime(&p, 3, VLC_PLAYER_SEEK_PRECISE, VLC_PLAYER_WHENCE_ABSOLUTE);
    assert(in.eof_held && in.paused_at_eof && !p.wakes && !p.updates);
    assert(p.seeks == 1);
    vlc_player_Resume(&p);
    assert(in.eof_held && in.paused_at_eof && !p.wakes && !p.updates);
    assert(p.seeks == 2);

    p.reject = false;
    in.recording = true;
    vlc_player_Resume(&p);
    assert(in.eof_held && in.paused_at_eof && !p.wakes && p.seeks == 2);
    in.recording = false;
    in.capabilities = 0;
    vlc_player_SeekByTime(&p, 3, VLC_PLAYER_SEEK_PRECISE, VLC_PLAYER_WHENCE_ABSOLUTE);
    assert(in.eof_held && in.paused_at_eof && !p.wakes && p.seeks == 2);

    in.capabilities = VLC_PLAYER_CAP_SEEK;
    vlc_player_SeekByPos(&p, 0.5, VLC_PLAYER_SEEK_PRECISE, VLC_PLAYER_WHENCE_ABSOLUTE);
    assert(!in.eof_held && !in.paused_at_eof && p.wakes == 1 && p.updates == 1);
    assert(p.seeks == 3);

    vlc_player_SeekByTime(&p, 5, VLC_PLAYER_SEEK_PRECISE, VLC_PLAYER_WHENCE_ABSOLUTE);
    assert(p.updates == 2 && p.wakes == 1);
    vlc_player_RestorePlaybackPos(&p);
    assert(p.restores == 1);
    in.eof_released = true;
    vlc_player_RestorePlaybackPos(&p);
    assert(p.restores == 1);
    p.input = NULL;
    vlc_player_RestorePlaybackPos(&p);
    assert(p.restores == 1);
}
"""

if __name__ == "__main__":
    names = [
        ("input.c", "vlc_player_input_CanSeekAtCurrentState"),
        ("input.c", "vlc_player_input_SeekByPos"),
        ("input.c", "vlc_player_input_SeekByTime"),
        ("player.c", "vlc_player_Resume"),
        ("player.c", "vlc_player_ResumeAfterEofSeek"),
        ("player.c", "vlc_player_SeekByPos"),
        ("player.c", "vlc_player_SeekByTime"),
        ("medialib.c", "vlc_player_RestorePlaybackPos"),
    ]
    with tempfile.TemporaryDirectory() as directory:
        source = Path(directory) / "test.c"
        source.write_text("\n".join([C, *(function(f, n) for f, n in names), TEST]))
        executable = source.with_suffix("")
        subprocess.run(shlex.split(os.environ.get("CC", "cc")) +
                       ["-std=c11", "-Wall", "-Wextra", "-Werror", str(source), "-o", str(executable)],
                       check=True)
        subprocess.run([str(executable)], check=True)
