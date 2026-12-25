#!/usr/bin/env python3
"""A sector that stays unreadable on POSIX makes the player wait only once.
A drive or share that is gone is an error, not the end of the file."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "modules/access/file.c").read_text()
start = source.index("static ssize_t Read (stream_t *p_access, void *p_buffer, size_t i_len)\n{")
read = source[start:source.index("/*****", start)]
header = (ROOT / "modules/access/file_recovery.h").read_text()
start = header.index("static inline bool file_error_CanRetry", header.index("typedef int file_read_error_t"))
decisions = header[start:header.index("#endif /* _WIN32 */", start)]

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
#define VLC_UNUSED(x) ((void)(x))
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
    bool terminal_read_error;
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
static int fault; // of every read, 0: only of a bad sector
static bool gone, returned, reported;
static int seek_fault, bad_seeks; // of the file opened again: error and how often

static ssize_t ReadOnce(access_sys_t *sys, int fd, void *dst, size_t size, file_read_error_t *error)
{
    (void)sys; (void)dst; (void)size;
    if (fault && !(returned && fd == 8))
    {
        *error = errno = fault;
        return -1;
    }
    if (!fault && offset >= 4096 && offset < 8192)
    {
        *error = errno = EIO;
        return -1;
    }
    *error = 0;
    return 4;
}
static vlc_tick_t vlc_tick_now(void) { return now; }
static bool vlc_killed(void) { return false; }
static int vlc_msleep_i11e(vlc_tick_t t) { now += t; return 0; }
static bool vlc_dialog_is_cancelled(stream_t *s, vlc_dialog_id *id) { (void)s; (void)id; return false; }
static vlc_dialog_id *vlc_dialog_display_progress(stream_t *s, bool wait, float pos,
    const char *cancel, const char *title, const char *text)
{ (void)s; (void)wait; (void)pos; (void)cancel; (void)title; (void)text; return NULL; }
static void vlc_dialog_release(stream_t *s, vlc_dialog_id *id) { (void)s; (void)id; }
static int vlc_open(const char *path, int flags) { (void)path; (void)flags; ++opens; errno = ENOENT; return gone ? -1 : 8; }
static int vlc_close(int fd) { (void)fd; return 0; }
static bool file_identity_Matches(const void *identity, int fd) { (void)identity; (void)fd; return true; }
static off_t lseek(int fd, off_t pos, int whence)
{
    if (fd == 8 && bad_seeks > 0)
    {
        --bad_seeks;
        errno = seek_fault;
        return -1;
    }
    return whence == SEEK_SET ? offset = pos : offset;
}
static inline bool vlc_access_ReportFatalRead(stream_t *s) { (void)s; reported = true; return true; }
static inline void vlc_dialog_display_error(stream_t *s, const char *title, const char *fmt, ...)
{ (void)s; (void)title; (void)fmt; }
"""

MAIN = r"""
static void check_gone(int error, bool can_open, bool comes_back)
{
    access_sys_t sys = { .fd = 7, .can_recover = true, .failed_offset = -1 };
    stream_t stream = { .p_sys = &sys, .psz_filepath = "fixture" };
    char buffer[4];
    offset = 0;
    now = 0;
    fault = error;
    gone = !can_open;
    returned = comes_back;
    reported = false;
    if (comes_back)
    {
        assert(Read(&stream, buffer, sizeof(buffer)) == 4 && sys.fd == 8);
        assert(!reported && !sys.terminal_read_error);
    }
    else
    {
        assert(Read(&stream, buffer, sizeof(buffer)) == 0 && now <= 11000);
        assert(reported && sys.terminal_read_error);
        // No second wait for the demuxer that tries again
        const vlc_tick_t waited = now;
        assert(Read(&stream, buffer, sizeof(buffer)) == 0 && now == waited);
    }
    fault = 0;
    gone = returned = reported = false;
}

// The file is opened again, but the drive is gone before the seek.
static void check_seek(int error, int count, bool reads)
{
    access_sys_t sys = { .fd = 7, .can_recover = true, .failed_offset = -1 };
    stream_t stream = { .p_sys = &sys, .psz_filepath = "fixture" };
    char buffer[4];
    offset = now = 0;
    fault = EIO;
    returned = true;
    reported = false;
    seek_fault = error;
    bad_seeks = count;
    assert(Read(&stream, buffer, sizeof(buffer)) == (reads ? 4 : 0));
    assert(reported == !reads && sys.terminal_read_error == !reads);
    assert(now <= 11000);
    fault = bad_seeks = 0;
    returned = reported = false;
}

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
    assert(!reported);

    static const int network[] = {
        ENODEV, ESTALE, ETIMEDOUT, ENOTCONN, EHOSTDOWN, EHOSTUNREACH,
        ENETUNREACH, ECONNRESET,
    };
    for (size_t i = 0; i < sizeof(network) / sizeof(*network); ++i)
    {
        check_gone(network[i], false, false);
        check_gone(network[i], true, false);
        check_gone(network[i], true, true);
    }
    check_gone(EIO, false, false); // a drive that was pulled out
    check_seek(ENODEV, 1, true);
    check_seek(ENODEV, 1000, false);
    check_seek(EINVAL, 1, false);
}
"""

with tempfile.TemporaryDirectory() as directory:
    test = Path(directory) / "reread.c"
    test.write_text(PREFIX + decisions + read + MAIN)
    runner = Path(directory) / "reread"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c17", "-Wall", "-Wextra", "-Werror",
                    str(test), "-o", str(runner)], check=True)
    subprocess.run([str(runner)], check=True)
