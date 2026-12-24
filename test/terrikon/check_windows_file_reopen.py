#!/usr/bin/env python3
"""Exercise the actual Win32-only recovery loop with synthetic local handles."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
FILE = ROOT / "modules/access/file.c"
source = FILE.read_text()
start = source.index("static ssize_t Read (stream_t *p_access, void *p_buffer, size_t i_len)\n{")
end = source.index("/*****", start)
read = source[start:end]

PREFIX = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <errno.h>
#include <sys/types.h>

#define _WIN32 1
#define VLC_TICK_FROM_MS(x) (x)
#define VLC_TICK_FROM_SEC(x) ((x) * 1000)
#define __MIN(a, b) ((a) < (b) ? (a) : (b))
#define __MAX(a, b) ((a) > (b) ? (a) : (b))
#define ERROR_SUCCESS 0
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_CRC 23
#define ERROR_OPERATION_ABORTED 995
#define FALSE 0
#define O_RDONLY 0
#define O_NONBLOCK 0
#define SEEK_SET 0
#define _(x) x
static void ignore_log(const char *format, ...) { (void)format; }
#define msg_Dbg(obj, ...) ignore_log(__VA_ARGS__)
#define msg_Info(...) ((void)0)
#define msg_Warn(...) ((void)0)
#define msg_Err(...) ((void)error)

typedef bool vlc_dialog_id;
typedef int64_t vlc_tick_t;
typedef unsigned long DWORD;
typedef DWORD file_read_error_t;

typedef struct {
    int fd;
    bool can_recover, is_remote, is_named_playback_file, terminal_read_error;
    struct { uint64_t size; } identity;
    int64_t read_offset;
} access_sys_t;
typedef struct {
    access_sys_t *p_sys;
    const char *psz_filepath;
} stream_t;

enum scenario { RECOVER, WRONG_FILE, CANCEL, STOP, TIMEOUT, BAD_SECTOR, UNIDENTIFIED };
static enum scenario scenario;
static vlc_tick_t now, last_open;
static bool old_closed, replacement_closed, shown, released, reported;
static int opens;
static DWORD last_error;

static ssize_t ReadOnce(access_sys_t *sys, int fd, void *dst, size_t size, file_read_error_t *error)
{
    (void)sys; (void)dst; (void)size;
    if (fd == 8) {
        assert(old_closed && opens == 2);
        *error = ERROR_SUCCESS;
        return 4;
    }
    assert(fd == 7 && !old_closed);
    if (scenario == BAD_SECTOR) {
        if (sys->read_offset < INT64_C(0x100010000)) {
            *error = ERROR_SUCCESS;
            return 4;
        }
        *error = ERROR_CRC;
        errno = EIO;
        return -1;
    }
    *error = ERROR_FILE_NOT_FOUND;
    errno = EIO;
    return -1;
}

static bool file_error_CanRetry(DWORD error, bool remote)
{ (void)remote; return error == ERROR_FILE_NOT_FOUND; }
static bool file_error_CanReopen(DWORD error, bool remote)
{ return file_error_CanRetry(error, remote); }
static vlc_tick_t vlc_tick_now(void) { return now; }
static bool vlc_killed(void) { return scenario == STOP && now >= 1200; }
static int vlc_msleep_i11e(vlc_tick_t t) { now += t; return vlc_killed(); }
static bool vlc_dialog_is_cancelled(stream_t *s, vlc_dialog_id *id)
{ (void)s; assert(id == &shown); return scenario == CANCEL && now >= 1200; }
static vlc_dialog_id *vlc_dialog_display_progress(stream_t *s, bool wait, float pos,
                                               const char *cancel, const char *title,
                                               const char *text)
{
    (void)s; (void)wait; (void)pos; (void)cancel; (void)title; (void)text;
    assert(now >= 1000 && !shown);
    shown = true;
    return &shown;
}
static void vlc_dialog_release(stream_t *s, vlc_dialog_id *id)
{ (void)s; assert(id == &shown && !released); released = true; }
static void vlc_dialog_display_error(stream_t *s, const char *title, const char *fmt, const char *text)
{ (void)s; (void)title; (void)fmt; (void)text; assert(scenario != CANCEL); }
static bool vlc_access_ReportFatalRead(stream_t *s)
{ (void)s; assert(!reported); return reported = true; }
static void SetLastError(DWORD error) { last_error = error; }
static DWORD GetLastError(void) { return last_error; }
static int vlc_open(const char *p, int flags)
{
    (void)p; (void)flags;
    assert(old_closed && now >= last_open + 1500);
    assert(now < 60000);
    last_open = now;
    ++opens;
    if (opens == 1 || scenario == TIMEOUT) {
        last_error = ERROR_FILE_NOT_FOUND;
        if (scenario == RECOVER)
        {
            // An OS call is allowed to take time. Leave the full reopen
            // interval after it returns, not just start-to-start.
            now += 100;
            last_open = now;
        }
        return -1;
    }
    return 8;
}
static int vlc_close(int fd)
{
    if (fd == 7) {
        assert(!old_closed && opens == 0 && now == 0);
        old_closed = true;
    } else {
        assert(fd == 8 && !replacement_closed);
        replacement_closed = true;
    }
    return 0;
}
static bool file_identity_Matches(const void *identity, int fd)
{ assert(identity && fd == 8); return scenario != WRONG_FILE; }
static int64_t _lseeki64(int fd, int64_t pos, int whence)
{ assert(fd == 8 && pos == INT64_C(0x100010000) && !whence); return pos; }
static int64_t file_read_AdvanceOffset(int64_t pos, ssize_t n)
{ return pos + n; }
"""

SUFFIX = r"""
static void check(enum scenario test)
{
    scenario = test;
    now = last_open = opens = 0;
    old_closed = replacement_closed = shown = released = reported = false;
    access_sys_t sys = {
        .fd = 7, .can_recover = true, .is_named_playback_file = true,
        .read_offset = INT64_C(0x100010000), .identity.size = INT64_C(0x100020000),
    };
    stream_t stream = { .p_sys = &sys, .psz_filepath = "fixture" };
    char buffer[4];
    const ssize_t read = Read(&stream, buffer, sizeof(buffer));
    assert(old_closed && shown && released);
    if (test == RECOVER)
    {
        assert(read == 4 && sys.fd == 8 && !replacement_closed && !reported);
        assert(sys.read_offset == INT64_C(0x100010004));
        return;
    }
    assert(sys.fd == -1);
    if (test == STOP)
        assert(read == -1 && errno == EINTR && !reported);
    else
        assert(read == 0 && reported && sys.terminal_read_error);
    if (test == CANCEL || test == STOP)
        assert(opens == 0 && now <= 1500);
    if (test == WRONG_FILE)
        assert(opens == 2 && replacement_closed);
    if (test == TIMEOUT)
        assert(now == 60000 && opens == 39);
}

// The handle is still good: only this range cannot be read.
static void check_bad_sector(void)
{
    scenario = BAD_SECTOR;
    now = opens = 0;
    old_closed = shown = reported = false;
    access_sys_t sys = {
        .fd = 7, .can_recover = true, .is_named_playback_file = true,
        .read_offset = INT64_C(0x100010000), .identity.size = INT64_C(0x100020000),
    };
    stream_t stream = { .p_sys = &sys, .psz_filepath = "fixture" };
    char buffer[4];
    assert(Read(&stream, buffer, sizeof(buffer)) == 0);
    assert(sys.fd == 7 && !old_closed && !shown && !opens && now == 0);
    assert(!sys.terminal_read_error && !reported);
    sys.read_offset = 0; // the demuxer seeks back
    assert(Read(&stream, buffer, sizeof(buffer)) == 4 && sys.read_offset == 4);
}

// The drive is gone and the file cannot be opened again safely.
static void check_unidentified(void)
{
    scenario = UNIDENTIFIED;
    old_closed = reported = false;
    access_sys_t sys = { .fd = 7, .is_named_playback_file = true };
    stream_t stream = { .p_sys = &sys, .psz_filepath = "fixture" };
    char buffer[4];
    assert(Read(&stream, buffer, sizeof(buffer)) == 0);
    assert(sys.terminal_read_error && reported && !old_closed);
}

int main(void)
{
    check_bad_sector();
    check_unidentified();
    for (enum scenario s = RECOVER; s <= TIMEOUT; ++s)
        check(s);
}
"""

with tempfile.TemporaryDirectory() as dirname:
    scratch = Path(dirname)
    test = scratch / "reopen.c"
    test.write_text(PREFIX + read + SUFFIX)
    runner = scratch / "reopen"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c17", "-Wall", "-Wextra", "-Werror",
                    str(test), "-o", str(runner)], check=True)
    subprocess.run([str(runner)], check=True)
