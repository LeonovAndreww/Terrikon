/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Check decoded pictures and scheduled audio, not just demux timestamps. */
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
#define MAX_FRAMES 400
#define MAX_PULSES 32

_Alignas(32) static unsigned char planes[3][W * H];
static atomic_int last = -1;
static atomic_uint nframes, npulses, bad_pictures;
static int frames[MAX_FRAMES];
static int64_t dates[MAX_FRAMES], pulses[MAX_PULSES];

static void *Lock(void *opaque, void **buffers)
{
    (void)opaque;
    for (unsigned i = 0; i < 3; ++i)
        buffers[i] = planes[i];
    return planes;
}

static void Display(void *opaque, void *picture)
{
    (void)opaque;
    (void)picture;
    int id = 0;
    bool bad = false;
    for (unsigned bit = 0; bit < 8; ++bit)
        for (unsigned row = 1; row <= 3; ++row)
        {
            const int v = planes[0][row * (H / 4) * W + bit * 40 + 20];
            if (row == 1 && v > 120)
                id |= 1 << bit;
            if ((abs(v - 32) > 18 && abs(v - 208) > 18) ||
                ((v > 120) != !!(id & (1 << bit))))
                bad = true;
        }
    if (bad || id >= 240)
        atomic_fetch_add(&bad_pictures, 1);
    if (atomic_exchange(&last, id) == id)
        return;
    unsigned n = atomic_load(&nframes);
    if (n < MAX_FRAMES)
    {
        frames[n] = id;
        dates[n] = libvlc_clock();
        atomic_store(&nframes, n + 1);
    }
}

static void Audio(void *opaque, const void *samples, unsigned count, int64_t pts)
{
    (void)opaque;
    const int16_t *p = samples;
    unsigned n = atomic_load(&npulses);
    for (unsigned i = 0; i < count && n < MAX_PULSES; ++i)
    {
        int64_t t = pts + (int64_t)i * 1000000 / 48000;
        if (abs(p[i]) > 2500 && (!n || llabs(t - pulses[n - 1]) > 500000))
        {
            pulses[n++] = t;
            atomic_store(&npulses, n);
        }
    }
}

static bool WaitFrame(int id)
{
    for (unsigned i = 0; i < 1000; ++i)
    {
        if (atomic_load(&bad_pictures))
            return false;
        if (atomic_load(&last) == id)
            return true;
        usleep(5000);
    }
    return false;
}

static bool Seek(libvlc_media_player_t *mp, int ms, int from, int expected)
{
    unsigned first = atomic_load(&nframes);
    if (libvlc_media_player_set_time(mp, (int64_t)ms * 1000, false) != 0)
        return false;
    int actual = -1;
    for (unsigned tries = 0; tries < 2000 && actual < 0; ++tries)
    {
        unsigned n = atomic_load(&nframes);
        for (; first < n; ++first)
            if (abs(frames[first] - from) > 4)
            {
                actual = frames[first];
                break;
            }
        if (actual < 0)
            usleep(5000);
    }
    printf("seek %d ms: first %d expected %d\n", ms, actual, expected);
    return abs(actual - expected) <= 2 && !atomic_load(&bad_pictures);
}

static bool CheckPlayback(const char *mode)
{
    bool gap = !strcmp(mode, "gap");
    int first_id = 0, second_id = 120;
    if (!strcmp(mode, "repeat"))
        first_id = 120;
    else if (!strcmp(mode, "reorder") || !strcmp(mode, "leading"))
    {
        first_id = 120;
        second_id = 0;
    }
    const unsigned length = 60;
    unsigned n = atomic_load(&nframes);
    bool ok = n == length * 2 && !atomic_load(&bad_pictures);
    for (unsigned i = 0; i < n && i < length * 2; ++i)
    {
        int expected = (i < length ? first_id : second_id) + (int)(i % length);
        if (frames[i] != expected)
        {
            fprintf(stderr, "picture %u: got %d expected %d\n",
                    i, frames[i], expected);
            ok = false;
            break;
        }
    }
    if (n != length * 2)
        fprintf(stderr, "got %u distinct frames, expected %u\n", n, length * 2);

    if (n == length * 2)
    {
        /* The initial displayed picture may be forced by vout. Match
         * one-second marks inside the two edits, not that startup image. */
        int64_t first = dates[30], second = dates[90];
        int64_t target = gap ? 3000000 : 2000000;
        if (llabs(second - first - target) > 80000)
            ok = false;
        bool aligned[2] = {false, false};
        unsigned count = atomic_load(&npulses);
        for (unsigned i = 0; i < count; ++i)
        {
            aligned[0] |= llabs(pulses[i] - first) < 60000;
            aligned[1] |= llabs(pulses[i] - second) < 60000;
            if (gap && pulses[i] > first + 950000 &&
                pulses[i] < first + 1950000)
            {
                fprintf(stderr, "audio from excluded/empty edit\n");
                ok = false;
            }
        }
        if (!aligned[0] || !aligned[1])
            ok = false;
        printf("inner video marks: %.3fs apart, audio aligned=%d/%d\n",
               (double)(second - first) / 1000000, aligned[0], aligned[1]);
    }
    return ok;
}

int main(int argc, char **argv)
{
    if (argc != 3)
        return 2;
    const char *args[] = { "--ignore-config", "--no-media-library",
        "--no-plugins-cache", "--dec-dev=none", "--no-drop-late-frames",
        "--file-caching=1000", "--quiet" };
    libvlc_instance_t *vlc = libvlc_new(sizeof(args) / sizeof(*args), args);
    if (!vlc)
        return 2;
    libvlc_media_player_t *mp = libvlc_media_player_new(vlc, NULL, NULL);
    libvlc_media_t *media = libvlc_media_new_path(argv[1]);
    if (!mp || !media)
        return 2;
    libvlc_video_set_callbacks(mp, Lock, NULL, Display, NULL);
    libvlc_video_set_format(mp, "I420", W, H, W);
    libvlc_audio_set_callbacks(mp, Audio, NULL, NULL, NULL, NULL, NULL);
    libvlc_audio_set_format(mp, "S16N", 48000, 1);
    libvlc_media_player_set_media(mp, media);
    bool ok = libvlc_media_player_play(mp) == 0;
    if (ok && !strcmp(argv[2], "seek"))
    {
        ok = WaitFrame(30) && Seek(mp, 2500, 30, 120) &&
             WaitFrame(130) && Seek(mp, 3500, 130, 135) &&
             WaitFrame(145) && Seek(mp, 1000, 145, 30);
    }
    else if (ok && !strcmp(argv[2], "seek-end"))
    {
        /* With B frames the target PTS can be after the end of the
         * decode range. The nearest sync point must still be in this edit. */
        ok = WaitFrame(30) && Seek(mp, 1960, 30, 59);
    }
    else if (ok)
    {
        ok = false;
        for (unsigned i = 0; i < 1500; ++i)
        {
            usleep(10000);
            if (i > 200 && libvlc_media_player_get_state(mp) == libvlc_Stopped)
            {
                ok = true;
                break;
            }
        }
        ok = ok && CheckPlayback(argv[2]);
    }
    libvlc_media_player_stop_async(mp);
    libvlc_media_player_release(mp);
    libvlc_media_release(media);
    libvlc_release(vlc);
    if (ok)
        puts("PASS edit-list pictures and audio");
    return !ok;
}
