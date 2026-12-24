#!/usr/bin/env python3
"""A sector that stays unreadable on POSIX makes the player wait only once."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "modules/access/file.c").read_text()
start = source.index("static ssize_t Read (stream_t *p_access, void *p_buffer, size_t i_len)\n{")
read = source[start:source.index("/*****", start)]

PREFIX = r"""
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#define VLC_TICK_FROM_MS(x) (x)
#define VLC_TICK_FROM_SEC(x) ((x) * 1000)
#define __MIN(a, b) ((a) < (b) ? (a) : (b))
#define O_RDONLY 0
#define O_NONBLOCK 0
#define SEEK_SET 0
#define SEEK_CUR 1
#define _(x) x
#define msg_Dbg(...) ((void)0)
#define msg_Info(...) ((void)0)
#define msg_Warn(...) ((void)0)
#define msg_Err(...) ((void)error)

typedef bool vlc_dialog_id;
typedef int64_t vlc_tick_t;
typedef int file_read_error_t;
typedef struct {
    int fd;
    bool can_recover;
    int identity;
    off_t failed_offset;
} access_sys_t;
typedef struct {
    access_sys_t *p_sys;
    const char *psz_filepath;
} stream_t;

static vlc_tick_t now;
static off_t offset;
static int opens;

static ssize_t ReadOnce(access_sys_t *sys, int fd, void *dst, size_t size, file_read_error_t *error)
{
    (void)sys; (void)fd; (void)dst; (void)size;
    if (offset >= 4096 && offset < 8192)
    {
        *error = errno = EIO;
        return -1;
    }
    *error = 0;
    return 4;
}
static bool file_error_CanRetry(int error, bool remote) { (void)remote; return error == EIO; }
static vlc_tick_t vlc_tick_now(void) { return now; }
static bool vlc_killed(void) { return false; }
static int vlc_msleep_i11e(vlc_tick_t t) { now += t; return 0; }
static bool vlc_dialog_is_cancelled(stream_t *s, vlc_dialog_id *id) { (void)s; (void)id; return false; }
static vlc_dialog_id *vlc_dialog_display_progress(stream_t *s, bool wait, float pos,
    const char *cancel, const char *title, const char *text)
{ (void)s; (void)wait; (void)pos; (void)cancel; (void)title; (void)text; return NULL; }
static void vlc_dialog_release(stream_t *s, vlc_dialog_id *id) { (void)s; (void)id; }
static int vlc_open(const char *path, int flags) { (void)path; (void)flags; ++opens; return 8; }
static int vlc_close(int fd) { (void)fd; return 0; }
static bool file_identity_Matches(const void *identity, int fd) { (void)identity; (void)fd; return true; }
static off_t lseek(int fd, off_t pos, int whence)
{ (void)fd; return whence == SEEK_SET ? offset = pos : offset; }
"""

MAIN = r"""
int main(void)
{
    access_sys_t sys = { .fd = 7, .can_recover = true, .failed_offset = -1 };
    stream_t stream = { .p_sys = &sys, .psz_filepath = "fixture" };
    char buffer[4];

    offset = 4096;
    assert(Read(&stream, buffer, sizeof(buffer)) == 0);
    assert(opens > 0 && now >= 9000 && now <= 11000);

    const vlc_tick_t waited = now;
    offset = 4096;
    assert(Read(&stream, buffer, sizeof(buffer)) == 0 && now == waited);

    offset = 0;
    assert(Read(&stream, buffer, sizeof(buffer)) == 4 && now == waited);

    // Elsewhere the drive gets its chance again.
    offset = 6000;
    assert(Read(&stream, buffer, sizeof(buffer)) == 0 && now > waited);
}
"""

with tempfile.TemporaryDirectory() as directory:
    test = Path(directory) / "reread.c"
    test.write_text(PREFIX + read + MAIN)
    runner = Path(directory) / "reread"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c17", "-Wall", "-Wextra", "-Werror",
                    str(test), "-o", str(runner)], check=True)
    subprocess.run([str(runner)], check=True)
