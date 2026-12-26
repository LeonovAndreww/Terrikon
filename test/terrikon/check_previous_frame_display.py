#!/usr/bin/env python3
"""A previous frame that was reported must reach the display, whenever the video
output thread runs: at once when it gets the picture, or only after the next
seek has ended."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "src/input/decoder.c").read_text()
start = source.index("static void Decoder_DisplayPreviousFrame(")
display = source[start:source.index("\n}\n", start) + 3]
start = source.index("    if( unlikely(prerolled) )\n")
preroll = source[start:source.index("\n    }\n", start) + 7]

PREFIX = r"""
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#define unlikely(x) (x)
#define msg_Dbg(...) ((void)0)
#define vlc_fifo_Assert(x) ((void)0)
#define decoder_Notify(owner, cb, status) ((void)(owner), ++answers)
typedef struct { int id; } picture_t;
typedef struct { int unused; } vout_thread_t;
typedef struct {
    void *p_fifo;
    int frames_countdown;
    struct { vout_thread_t *vout; } video;
} vlc_input_decoder_t;

static bool at_once;           /* when the video output thread runs */
static unsigned queued, asked; /* what it finds then */
static unsigned answers, displayed, lost;

static void Run(void)
{
    while (queued > 0)
    {
        --queued;
        if (asked > 0)
        {
            --asked;
            ++displayed;
        }
        else
            ++lost; /* late, as the clock is paused */
    }
}
static void picture_Release(picture_t *pic) { (void)pic; assert(false); }
static void vout_PutPicture(vout_thread_t *vout, picture_t *pic)
{ (void)vout; (void)pic; ++queued; if (at_once) Run(); }
static size_t vout_NextPicture(vout_thread_t *vout, size_t count)
{ (void)vout; asked += count; if (at_once) Run(); return 0; }
static void vout_FlushAll(vout_thread_t *vout)
{ (void)vout; lost += queued; queued = 0; }
"""

MAIN = r"""
static void EndPreroll(vlc_input_decoder_t *p_owner, bool prerolled)
{
    vout_thread_t *p_vout = p_owner->video.vout;
%s}

int main(void)
{
    vout_thread_t vout;
    picture_t pic;
    for (int i = 0; i < 2; ++i)
    {
        vlc_input_decoder_t owner = { .frames_countdown = -1, .video.vout = &vout };
        at_once = i;
        queued = asked = answers = displayed = lost = 0;
        for (unsigned step = 1; step <= 4; ++step)
        {
            EndPreroll(&owner, true);
            Decoder_DisplayPreviousFrame(&owner, &pic);
            assert(answers == step);
        }
        Run();
        assert(displayed == 4 && lost == 0 && asked == 0);

        /* A seek of the user still drops what was queued before */
        owner.frames_countdown = 1;
        queued = 3;
        EndPreroll(&owner, true);
        assert(queued == 0);
    }
}
"""

with tempfile.TemporaryDirectory() as directory:
    test = Path(directory) / "display.c"
    test.write_text(PREFIX + display + MAIN % preroll)
    runner = Path(directory) / "display"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c17", "-Wall", "-Wextra",
                    str(test), "-o", str(runner)], check=True)
    subprocess.run([str(runner)], check=True)
