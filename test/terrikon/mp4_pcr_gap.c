/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Observe the real input clock without relying on the video renderer's
 * separate scheduling of future pictures. */
#include <vlc/vlc.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define W 320
#define H 180
#define SEC 1000000

_Alignas(32) static unsigned char planes[3][W * H];
static atomic_int marker = -1;
static atomic_llong seen[150];
static atomic_int gaps;
static atomic_bool invalid;

static void Log(void *opaque, int level, const libvlc_log_t *ctx,
                const char *fmt, va_list args)
{
    (void)opaque; (void)level; (void)ctx; (void)args;
    if (strstr(fmt, "clock gap, unexpected stream discontinuity"))
        atomic_fetch_add(&gaps, 1);
}

static void *Lock(void *opaque, void **buffers)
{
    (void)opaque;
    for (unsigned i = 0; i < 3; i++)
        buffers[i] = planes[i];
    return planes;
}

static void Display(void *opaque, void *id)
{
    (void)opaque; (void)id;
    unsigned n = 0;
    for (unsigned bit = 0; bit < 8; bit++)
    {
        unsigned luma = planes[0][W * (H / 2) + bit * 40 + 20];
        if (luma > 120)
            n |= 1u << bit;
        if (abs((int)luma - 32) > 18 && abs((int)luma - 208) > 18)
            atomic_store(&invalid, true);
    }
    if (n >= 150)
    {
        atomic_store(&invalid, true);
        return;
    }
    long long unset = 0;
    atomic_compare_exchange_strong(&seen[n], &unset, libvlc_clock());
    atomic_store(&marker, (int)n);
}

static void Audio(void *opaque, const void *samples, unsigned count, int64_t pts)
{
    (void)opaque; (void)samples; (void)count; (void)pts;
}

static bool WaitMarker(int n, int64_t timeout)
{
    int64_t deadline = libvlc_clock() + timeout;
    while (atomic_load(&marker) < n && libvlc_clock() < deadline)
        usleep(2000);
    return atomic_load(&marker) >= n;
}

static bool WaitState(libvlc_media_player_t *mp, libvlc_state_t state,
                      int64_t timeout)
{
    int64_t deadline = libvlc_clock() + timeout;
    while (libvlc_media_player_get_state(mp) != state && libvlc_clock() < deadline)
        usleep(2000);
    return libvlc_media_player_get_state(mp) == state;
}

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL: %s (marker=%d, clock gaps=%d)\n", msg, \
                atomic_load(&marker), atomic_load(&gaps)); \
        ok = false; goto done; \
    } \
} while (0)

int main(int argc, char **argv)
{
    if (argc != 5)
        return 2;
    const char *args[] = {
        "--ignore-config", "--no-media-library", "--no-plugins-cache",
        "--avcodec-threads=1", "--dec-dev=none", "--no-drop-late-frames",
        "--deinterlace=0", "--verbose=2", argv[3], argv[4],
    };
    libvlc_instance_t *vlc = libvlc_new(sizeof(args) / sizeof(*args), args);
    if (!vlc)
        return 2;
    libvlc_log_set(vlc, Log, NULL);
    libvlc_media_player_t *mp = libvlc_media_player_new(vlc, NULL, NULL);
    libvlc_media_t *media = libvlc_media_new_path(argv[1]);
    if (!mp || !media)
    {
        if (mp)
            libvlc_media_player_release(mp);
        if (media)
            libvlc_media_release(media);
        libvlc_release(vlc);
        return 2;
    }

    bool ok = true;
    libvlc_video_set_callbacks(mp, Lock, NULL, Display, NULL);
    libvlc_video_set_format(mp, "I420", W, H, W);
    libvlc_audio_set_callbacks(mp, Audio, NULL, NULL, NULL, NULL, NULL);
    libvlc_audio_set_format(mp, "S16N", 48000, 1);
    libvlc_media_player_set_media(mp, media);
    CHECK(libvlc_media_player_play(mp) == 0, "play");
    CHECK(WaitMarker(59, 5 * SEC), "pre-gap frame");
    CHECK(atomic_load(&gaps) == 0, "PCR jumped across the empty interval");
    if (!strcmp(argv[2], "play"))
    {
        CHECK(WaitMarker(90, 7 * SEC), "post-gap frame");
        CHECK(atomic_load(&gaps) == 0, "input clock reanchored");
        /* The renderer has its own early-presentation bug. This test
         * only checks that the input clock did not collapse several
         * seconds to an immediate transition. It works independently
         * of that renderer fix. */
        long long gap = atomic_load(&seen[90]) - atomic_load(&seen[59]);
        CHECK(gap > 2 * SEC && gap < 5 * SEC, "collapsed or excessive gap");
        CHECK(WaitMarker(149, 6 * SEC), "last frame");
        CHECK(WaitState(mp, libvlc_Stopped, 4 * SEC), "EOF");
        CHECK(atomic_load(&gaps) == 0, "clock reset at EOF");
        for (unsigned n = 0; n < 150; n++)
        {
            bool expected = n < 60 || n >= 90;
            CHECK((atomic_load(&seen[n]) != 0) == expected, "frame sequence");
        }
        printf("presentation gap %lld ms\n", gap / 1000);
    }
    else
    {
        usleep(300000);
        CHECK(atomic_load(&marker) == 59, "future frame already visible");
        if (!strcmp(argv[2], "pause"))
        {
            libvlc_media_player_set_pause(mp, 1);
            CHECK(WaitState(mp, libvlc_Paused, SEC), "pause");
            usleep(400000);
            CHECK(atomic_load(&marker) == 59, "frame advanced while paused");
            libvlc_media_player_set_pause(mp, 0);
            CHECK(WaitMarker(90, 7 * SEC), "resume");
            CHECK(atomic_load(&gaps) == 0, "clock reset on resume");
        }
        else if (!strcmp(argv[2], "seek"))
        {
            CHECK(libvlc_media_player_set_time(mp, 6500 * 1000, false) == 0, "seek");
            CHECK(WaitMarker(105, 3 * SEC), "post-seek frame");
        }
        else if (!strcmp(argv[2], "stop"))
        {
            libvlc_media_player_stop_async(mp);
            CHECK(WaitState(mp, libvlc_Stopped, SEC), "stop");
            CHECK(atomic_load(&seen[90]) == 0, "future frame on stop");
        }
        else
            CHECK(false, "unknown mode");
    }
    CHECK(!atomic_load(&invalid), "corrupt frame");
done:
    libvlc_media_player_stop_async(mp);
    libvlc_media_player_release(mp);
    libvlc_media_release(media);
    libvlc_release(vlc);
    if (ok)
        printf("PASS: %s\n", argv[2]);
    return ok ? 0 : 1;
}
