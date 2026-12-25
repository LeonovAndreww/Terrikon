#!/usr/bin/env python3
"""A D-Bus request to play counts as one from outside, one to add does not."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

DBUS = Path(__file__).resolve().parents[2] / "modules/control/dbus"


def method(file_name, name):
    source = (DBUS / file_name).read_text()
    start = source.index(f"DBUS_METHOD( {name} )")
    return source[start:source.index("\n}\n", start) + 3]


STUBS = r"""
#include <assert.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#define unlikely(x) (x)
#define DBUS_METHOD(name) static int name(void *p_conn, const struct message *p_from, void *p_this)
#define REPLY_INIT (void)p_conn; (void)p_this
#define REPLY_SEND return 0
#define DBUS_HANDLER_RESULT_NOT_YET_HANDLED 1
#define DBUS_HANDLER_RESULT_NEED_MEMORY 2
#define DBUS_MPRIS_APPEND "/append"
#define DBUS_MPRIS_NOTRACK "/none"
#define MPRIS_TRACKID_FORMAT "/track/%zu"
enum { DBUS_TYPE_INVALID, DBUS_TYPE_STRING, DBUS_TYPE_OBJECT_PATH, DBUS_TYPE_BOOLEAN };
#define msg_Err(o, ...) ((void)0)
#define msg_Warn(o, ...) ((void)0)
typedef struct { const char *message; } DBusError;
typedef unsigned dbus_bool_t;
typedef int vlc_object_t;
struct message { const char *after; bool play; };
#define dbus_error_init(e) ((e)->message = NULL)
#define dbus_error_is_set(e) ((e)->message != NULL)
#define dbus_error_free(e) ((void)(e))
static void dbus_message_get_args(const struct message *m, DBusError *e, ...)
{
    (void)e;
    va_list ap;
    va_start(ap, e);
    for (int type; (type = va_arg(ap, int)) != DBUS_TYPE_INVALID;)
        if (type == DBUS_TYPE_BOOLEAN)
            *va_arg(ap, dbus_bool_t *) = m->play;
        else
            *va_arg(ap, const char **) = type == DBUS_TYPE_STRING ? "file:///a" : m->after;
    va_end(ap);
}
typedef int input_item_t;
static input_item_t media;
#define input_item_New(uri, name) ((void)(uri), &media)
#define input_item_Release(item) ((void)(item))
typedef struct { bool locked; size_t count; int played, external; } vlc_playlist_t;
static vlc_playlist_t playlist_;
#define PL (&playlist_)
static void vlc_playlist_Lock(vlc_playlist_t *p) { assert(!p->locked); p->locked = true; }
static void vlc_playlist_Unlock(vlc_playlist_t *p) { assert(p->locked); p->locked = false; }
static size_t vlc_playlist_Count(vlc_playlist_t *p) { return p->count; }
static void vlc_playlist_InsertOne(vlc_playlist_t *p, size_t i, input_item_t *item)
{ (void)item; assert(p->locked && i <= p->count); p->count++; }
static inline void vlc_playlist_PlayAt(vlc_playlist_t *p, size_t i)
{ assert(p->locked && i < p->count); p->played++; }
static inline void vlc_playlist_PlayAtExternal(vlc_playlist_t *p, size_t i)
{ vlc_playlist_PlayAt(p, i); p->external++; }
static ssize_t vlc_playlist_IndexOfId(vlc_playlist_t *p, uint64_t id)
{ assert(p->locked); return id < p->count ? (ssize_t)id : -1; }
#define InvalidTrackId(conn, from, id, self) ((void)(self), -1)
"""

MAIN = r"""
int main(void)
{
    assert(AddTrack(NULL, &(struct message) { "/append", false }, NULL) == 0);
    assert(PL->count == 1 && PL->played == 0 && PL->external == 0);
    assert(AddTrack(NULL, &(struct message) { "/append", true }, NULL) == 0);
    assert(PL->count == 2 && PL->played == 1 && PL->external == 1);
    assert(OpenUri(NULL, &(struct message) { NULL, false }, NULL) == 0);
    assert(PL->count == 3 && PL->played == 2 && PL->external == 2);
    assert(GoTo(NULL, &(struct message) { "/track/1", false }, NULL) == 0);
    assert(PL->count == 3 && PL->played == 3 && PL->external == 3);
    assert(GoTo(NULL, &(struct message) { "/track/9", false }, NULL) == -1);
    assert(!PL->locked && PL->played == 3 && PL->external == 3);
    return 0;
}
"""

with tempfile.TemporaryDirectory() as scratch:
    test = Path(scratch) / "dbus.c"
    test.write_text(STUBS + method("dbus_tracklist.c", "AddTrack")
                    + method("dbus_tracklist.c", "GoTo")
                    + method("dbus_player.c", "OpenUri") + MAIN)
    runner = Path(scratch) / "dbus"
    subprocess.run(shlex.split(os.environ.get("CC", "cc"))
                   + ["-std=gnu17", "-Wall", "-Wextra", "-Werror",
                      str(test), "-o", str(runner)], check=True)
    subprocess.run([str(runner)], check=True)
