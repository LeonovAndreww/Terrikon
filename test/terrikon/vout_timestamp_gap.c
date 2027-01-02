/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Observe actual presentations, rather than the input's reported position. */
#include <vlc/vlc.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define W 320
#define H 180
#define LAST 149
#define MS 1000
#define SEC (1000 * MS)

_Alignas(32) static unsigned char planes[3][W * H];
static atomic_int current = -1;
static atomic_llong seen[LAST + 1];
static atomic_bool invalid;
static atomic_llong start;

static void *Lock(void *opaque, void **buffer)
{
    (void)opaque;
    for (unsigned i = 0; i < 3; ++i)
        buffer[i] = planes[i];
    return planes;
}

static void Display(void *opaque, void *id)
{
    (void)opaque;
    (void)id;
    unsigned marker = 0;
    for (unsigned bit = 0; bit < 8; ++bit)
    {
        unsigned luma = planes[0][W * (H / 2) + bit * 40 + 20];
        if (luma > 120)
            marker |= 1u << bit;
        if (abs((int)luma - 32) > 18 && abs((int)luma - 208) > 18)
            atomic_store(&invalid, true);
    }
    if (marker > LAST)
    {
        atomic_store(&invalid, true);
        return;
    }
    long long unset = 0;
    atomic_compare_exchange_strong(&seen[marker], &unset,
                                    libvlc_clock() - atomic_load(&start));
    atomic_store(&current, (int)marker);
}

static void Audio(void *opaque, const void *samples, unsigned count, int64_t pts)
{
    (void)opaque; (void)samples; (void)count; (void)pts;
}

static bool WaitMarker(int marker, int64_t limit)
{
    int64_t deadline = libvlc_clock() + limit;
    while (atomic_load(&current) < marker && libvlc_clock() < deadline)
        usleep(2000);
    return atomic_load(&current) >= marker;
}

static bool WaitState(libvlc_media_player_t *mp, libvlc_state_t state,
                      int64_t limit)
{
    int64_t deadline = libvlc_clock() + limit;
    while (libvlc_media_player_get_state(mp) != state && libvlc_clock() < deadline)
        usleep(2000);
    return libvlc_media_player_get_state(mp) == state;
}

#define CHECK(cond, ...) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL: "); fprintf(stderr, __VA_ARGS__); \
        fprintf(stderr, " (marker=%d)\n", atomic_load(&current)); \
        ok = false; goto done; \
    } \
} while (0)

int main(int argc, char **argv)
{
    if (argc < 3 || argc > 4)
        return 2;
    const char *args[] = {
        "--ignore-config", "--no-media-library", "--no-plugins-cache",
        "--aout=dummy",
        "--dec-dev=none", "--no-drop-late-frames", "--file-caching=1000",
        "--verbose=1", argc == 4 ? argv[3] : "--clock-master=auto",
        !strcmp(argv[2], "slow") ? "--rate=0.5" : "--rate=1.0",
        (!strcmp(argv[2], "yadif") || !strcmp(argv[2], "cycle-yadif"))
            ? "--deinterlace=1" : "--deinterlace=0",
        "--deinterlace-mode=yadif",
    };
    libvlc_instance_t *vlc = libvlc_new(sizeof(args) / sizeof(*args), args);
    if (!vlc)
        return 2;
    libvlc_media_player_t *mp = libvlc_media_player_new(vlc, NULL, NULL);
    libvlc_media_t *media = libvlc_media_new_path(argv[1]);
    bool ok = true;
    if (!mp || !media)
    {
        if (mp)
            libvlc_media_player_release(mp);
        if (media)
            libvlc_media_release(media);
        libvlc_release(vlc);
        return 2;
    }
    libvlc_video_set_callbacks(mp, Lock, NULL, Display, NULL);
    libvlc_video_set_format(mp, "I420", W, H, W);
    libvlc_audio_set_callbacks(mp, Audio, NULL, NULL, NULL, NULL, NULL);
    libvlc_audio_set_format(mp, "S16N", 48000, 1);
    libvlc_media_player_set_media(mp, media);
    atomic_store(&start, libvlc_clock());
    CHECK(libvlc_media_player_play(mp) == 0, "play");
    bool short_gap = !strcmp(argv[2], "short");
    bool fps = !strcmp(argv[2], "fps");
    bool yadif = !strcmp(argv[2], "yadif");
    bool fast = !strcmp(argv[2], "fast");
    bool slow = !strcmp(argv[2], "slow");
    bool long_gap = !strcmp(argv[2], "long");
    bool tail = !strcmp(argv[2], "tail");
    bool cycle = !strncmp(argv[2], "cycle", 5);
    bool cycle_gap = !strcmp(argv[2], "cycle");
    const int before = cycle && !cycle_gap ? 30 : fps ? 58 : 59;
    const int after = short_gap ? 66 : 90;
    if (fast)
    {
        CHECK(WaitMarker(15, 8 * SEC), "start before rate change");
        CHECK(libvlc_media_player_set_rate(mp, 2.f) == 0, "set speed");
    }
    CHECK(WaitMarker(before, 8 * SEC), "last pre-gap frame");

    if (cycle)
    {
        if (cycle_gap)
        {
            usleep(200 * MS);
            CHECK(atomic_load(&current) == 59, "future frame already visible");
        }
        libvlc_media_player_set_pause(mp, 1);
        CHECK(WaitState(mp, libvlc_Paused, 500 * MS), "initial pause");
        usleep(200 * MS);
        for (int i = 0; i < 5; ++i)
        {
            libvlc_media_player_set_pause(mp, 0);
            CHECK(WaitState(mp, libvlc_Playing, 500 * MS), "resume");
            usleep(2000);
            libvlc_media_player_set_pause(mp, 1);
            CHECK(WaitState(mp, libvlc_Paused, 500 * MS), "repause");
        }
        /* The player state notification can precede the final presentation.
         * On a gap no new picture can be due; issue the step immediately
         * to exercise the resume/pause race. */
        if (!cycle_gap)
            usleep(100 * MS);
        int previous = atomic_load(&current);
        CHECK(!cycle_gap || previous == 59, "unexpected frame on rapid pause");
        int next = cycle_gap ? 90 : previous + 1;
        libvlc_media_player_next_frame(mp);
        CHECK(WaitMarker(next, 500 * MS), "first step after rapid pause");
        CHECK(atomic_load(&current) == next, "first step skipped a frame");
        libvlc_media_player_next_frame(mp);
        CHECK(WaitMarker(next + 1, 500 * MS), "second step after rapid pause");
        CHECK(atomic_load(&current) == next + 1, "second step skipped a frame");
        if (!strcmp(argv[2], "cycle-cfr"))
        {
            libvlc_media_player_previous_frame(mp);
            int64_t deadline = libvlc_clock() + 2 * SEC;
            while (atomic_load(&current) != next && libvlc_clock() < deadline)
                usleep(2000);
            CHECK(atomic_load(&current) == next, "previous frame");
            libvlc_media_player_next_frame(mp);
            CHECK(WaitMarker(next + 1, 500 * MS), "step after previous");
            CHECK(atomic_load(&current) == next + 1, "step after previous skipped");
        }
        libvlc_media_player_set_pause(mp, 0);
        CHECK(WaitState(mp, libvlc_Playing, 500 * MS), "resume after steps");
        CHECK(WaitMarker(LAST - 1, 6 * SEC), "last frame after steps");
        CHECK(WaitState(mp, libvlc_Stopped, 3 * SEC), "EOF after steps");
    }
    else if (yadif || fps)
    {
        /* A temporal filter can consume the first post-gap input to emit
         * the previous frame. Do not delay that previous frame with the
         * raw-input gate. Filter-output scheduling is separate. */
        if (yadif)
        {
            int64_t last_interval = atomic_load(&seen[59]) -
                                    atomic_load(&seen[58]);
            CHECK(atomic_load(&seen[58]) != 0 && last_interval > 0 &&
                  last_interval < 150 * MS, "temporal filter input delayed");
        }
        CHECK(WaitMarker(after, 4 * SEC), "filter output after gap");
        CHECK(WaitMarker(LAST - 1, 6 * SEC), "filter final frame");
        CHECK(WaitState(mp, libvlc_Stopped, 3 * SEC), "filter EOF");
    }
    else if (!strcmp(argv[2], "play") || short_gap || fast || slow
     || long_gap || tail)
    {
        CHECK(WaitMarker(after, 6 * SEC), "first post-gap frame");
        int64_t gap = atomic_load(&seen[after]) - atomic_load(&seen[before]);
        int64_t expected = (int64_t)(after - before) * SEC / 30;
        if (fast)
            expected /= 2;
        else if (slow)
            expected *= 2;
        else if (long_gap)
            expected += 3 * SEC;
        /* Allow scheduling jitter, but never the old ~80 ms presentation. */
        int64_t tolerance = short_gap || fast ? 80 * MS : 180 * MS;
        CHECK(llabs(gap - expected) < tolerance,
              "expected %lld ms gap, got %lld ms",
              (long long)(expected / MS), (long long)(gap / MS));
        const int last = tail ? after : LAST;
        CHECK(WaitMarker(last, 6 * SEC), "last frame");
        CHECK(WaitState(mp, libvlc_Stopped, 3 * SEC), "EOF");
        {
            int64_t last_time = 0;
            for (unsigned i = 0; i <= LAST; ++i)
            {
                int64_t time = atomic_load(&seen[i]);
                CHECK((time != 0) == ((int)i <= before ||
                      ((int)i >= after && (int)i <= last)),
                      "wrong presentation sequence at %u", i);
                if (time != 0)
                {
                    CHECK(time >= last_time, "out-of-order picture %u", i);
                    last_time = time;
                }
            }
        }
        printf("gap %lld ms\n", (long long)(gap / MS));
    }
    else if (!strcmp(argv[2], "corrupt"))
    {
        /* Do not require a particular presentation for an hour-ahead
         * timestamp. The existing corrupt timestamp cap must still allow
         * the user to stop without waiting for it. */
        libvlc_media_player_stop_async(mp);
        CHECK(WaitState(mp, libvlc_Stopped, 500 * MS), "stop with bogus PTS");
    }
    else
    {
        /* Wait well past the old 80 ms render cap, but remain within the gap. */
        usleep(200 * MS);
        CHECK(atomic_load(&current) == 59, "future frame already visible");
        int64_t begin = libvlc_clock();
        if (!strcmp(argv[2], "pause") || !strcmp(argv[2], "step"))
        {
            libvlc_media_player_set_pause(mp, 1);
            CHECK(WaitState(mp, libvlc_Paused, 500 * MS), "pause responsiveness");
            /* Wait beyond the original deadline of the first post-gap frame. */
            usleep(1100 * MS);
            CHECK(atomic_load(&current) == 59, "frame changed while paused");
            if (!strcmp(argv[2], "step"))
            {
                libvlc_media_player_next_frame(mp);
                CHECK(WaitMarker(90, 500 * MS), "step through gap");
                CHECK(atomic_load(&current) == 90, "step skipped a frame");
            }
            else
            {
                libvlc_media_player_set_pause(mp, 0);
                usleep(200 * MS);
                CHECK(atomic_load(&current) == 59, "resume displayed future frame");
                CHECK(WaitMarker(90, 3 * SEC), "resume after gap");
            }
        }
        else if (!strcmp(argv[2], "seek"))
        {
            CHECK(libvlc_media_player_set_time(mp, 4200 * MS, false) == 0,
                  "seek request");
            CHECK(WaitMarker(125, 2 * SEC), "seek during gap");
            CHECK(atomic_load(&seen[90]) == 0, "stale pre-seek picture");
        }
        else if (!strcmp(argv[2], "stop"))
        {
            libvlc_media_player_stop_async(mp);
            CHECK(WaitState(mp, libvlc_Stopped, 500 * MS), "stop responsiveness");
            CHECK(libvlc_clock() - begin < 500 * MS, "stop too slow");
            CHECK(atomic_load(&seen[90]) == 0, "future frame on stop");
        }
        else
            CHECK(false, "unknown mode");
    }

    CHECK(!atomic_load(&invalid), "corrupt picture");
done:
    libvlc_media_player_stop_async(mp);
    libvlc_media_player_release(mp);
    libvlc_media_release(media);
    libvlc_release(vlc);
    if (ok)
        printf("PASS: %s\n", argv[2]);
    return ok ? 0 : 1;
}
