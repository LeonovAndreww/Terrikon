/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <vlc/vlc.h>
#include <assert.h>
#include <stdatomic.h>
#include <time.h>
#include <stdio.h>

struct playback
{
    atomic_int reason;
    atomic_int position;
    atomic_int stopped_position;
    atomic_uint stopping_count;
    atomic_bool stopped;
};

static void Position(void *opaque, libvlc_time_t time, double pos)
{
    (void)time;
    struct playback *p = opaque;
    atomic_store(&p->position, (int)(pos * 1000));
}

static void Stopping(void *opaque, libvlc_media_t *media,
                     libvlc_stopping_reason_t reason)
{
    (void)media;
    struct playback *p = opaque;
    atomic_store(&p->stopped_position, atomic_load(&p->position));
    atomic_store(&p->reason, reason);
    atomic_fetch_add(&p->stopping_count, 1);
}

static void State(void *opaque, libvlc_state_t state)
{
    struct playback *p = opaque;
    if (state == libvlc_Stopped)
        atomic_store(&p->stopped, true);
}

static const struct libvlc_media_player_cbs callbacks = {
    .on_media_stopping = Stopping,
    .on_position_changed = Position,
    .on_state_changed = State,
};

static void WaitStopped(struct playback *p)
{
    const struct timespec interval = { .tv_nsec = 10000000L };
    for (unsigned i = 0; i < 2000 && !atomic_load(&p->stopped); ++i)
        nanosleep(&interval, NULL);
    assert(atomic_load(&p->stopped));
}

/* The stop time comes before the bad part, which the buffer has met by then */
static void CheckStopTime(libvlc_instance_t *instance)
{
    struct playback p = { .reason = -1 };
    libvlc_media_t *media = libvlc_media_new_location("terrikon-read-error://fault");
    assert(media);
    libvlc_media_add_option(media, "start-time=7");
    libvlc_media_add_option(media, "stop-time=9");
    libvlc_media_player_t *player = libvlc_media_player_new_from_media(
        instance, media, &callbacks, &p);
    assert(player && libvlc_media_player_play(player) == 0);
    WaitStopped(&p);
    printf("stop time: stopping reason=%d\n", atomic_load(&p.reason));
    assert(atomic_load(&p.reason) == libvlc_stopping_reason_eos);
    libvlc_media_player_release(player);
    libvlc_media_release(media);
}

static void Check(libvlc_instance_t *instance, bool fault)
{
    struct playback p = { .reason = -1 };
    libvlc_media_t *media = libvlc_media_new_location(fault
        ? "terrikon-read-error://fault" : "terrikon-read-error://normal");
    assert(media);
    libvlc_media_player_t *player = libvlc_media_player_new_from_media(
        instance, media, &callbacks, &p);
    assert(player);
    libvlc_media_t *next = NULL;
    if (fault)
    {
        next = libvlc_media_new_location("terrikon-read-error://normal");
        assert(next);
        libvlc_media_player_set_next_media(player, next);
    }
    assert(libvlc_media_player_play(player) == 0);
    WaitStopped(&p);
    const int reason = atomic_load(&p.reason);
    const int position = atomic_load(&p.stopped_position);
    printf("fault=%d stopping reason=%d position/1000=%d\n", fault, reason, position);
    assert(reason == (int)(fault ? libvlc_stopping_reason_error
                                : libvlc_stopping_reason_eos));
    assert(atomic_load(&p.stopping_count) == 1);
    if (fault)
    {
        /* The read fails half way, but the prefetch buffer meets that at once:
         * what it holds is played first. */
        assert(position > 400 && position < 1000);
        libvlc_media_t *current = libvlc_media_player_get_media(player);
        assert(current == media);
        libvlc_media_release(current);

        atomic_store(&p.stopped, false);
        assert(libvlc_media_player_play(player) == 0);
        WaitStopped(&p);
        assert(atomic_load(&p.reason) == libvlc_stopping_reason_error);
        assert(atomic_load(&p.stopping_count) == 2);
        current = libvlc_media_player_get_media(player);
        assert(current == media);
        libvlc_media_release(current);

        atomic_store(&p.stopped, false);
        libvlc_media_player_set_media(player, next);
        assert(libvlc_media_player_play(player) == 0);
        WaitStopped(&p);
        assert(atomic_load(&p.reason) == libvlc_stopping_reason_eos);
        assert(atomic_load(&p.stopping_count) == 3);
        libvlc_media_release(next);
    }
    libvlc_media_player_release(player);
    libvlc_media_release(media);
}

int main(void)
{
    const char *args[] = { "--ignore-config", "--no-media-library",
        "--no-plugins-cache", "--no-video", "--aout=dummy",
        "--stream-filter=prefetch", "--prefetch-buffer-size=32",
        "--file-caching=100", "-vv" };
    libvlc_instance_t *instance = libvlc_new(sizeof(args) / sizeof(args[0]), args);
    assert(instance);
    Check(instance, false);
    CheckStopTime(instance);
    Check(instance, true);
    libvlc_release(instance);
    return 0;
}
