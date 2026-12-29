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
static atomic_bool record_denied, recorded;
static int frames[MAX_FRAMES];
static int64_t dates[MAX_FRAMES], pulses[MAX_PULSES];
static uint64_t hashes[MAX_FRAMES];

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
        uint64_t hash = UINT64_C(14695981039346656037);
        for (unsigned p = 0; p < 3; ++p)
            for (unsigned j = 0; j < (p ? W * H / 4 : W * H); ++j)
                hash = (hash ^ planes[p][j]) * UINT64_C(1099511628211);
        hashes[n] = hash;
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

/* A seek may release several scheduled pictures between two polling
 * iterations. Use the callback's recorded sequence, not only last. */
static bool WaitObserved(int id)
{
    unsigned first = 0;
    for (unsigned tries = 0; tries < 1000; ++tries)
    {
        unsigned n = atomic_load(&nframes);
        for (; first < n; ++first)
            if (frames[first] == id)
                return !atomic_load(&bad_pictures);
        if (atomic_load(&bad_pictures))
            return false;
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

static bool CheckPlayback(bool reverse, bool gap, int length)
{
    unsigned n = atomic_load(&nframes);
    bool ok = n == (unsigned)(length * 2) && !atomic_load(&bad_pictures);
    for (unsigned i = 0; i < n && i < (unsigned)(length * 2); ++i)
    {
        int offset = i < (unsigned)length
                   ? (reverse ? 120 : 0) : (reverse ? 0 : 120) - length;
        if (frames[i] != (int)i + offset)
        {
            fprintf(stderr, "picture %u: got %d expected %d\n",
                    i, frames[i], (int)i + offset);
            ok = false;
            break;
        }
    }
    if (n != (unsigned)(length * 2))
        fprintf(stderr, "got %u distinct frames, expected %d\n", n, length * 2);

    if (length == 60 && n == 120)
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

static bool CheckCut(const char *mode)
{
    int first = 0, second = 135;
    int pulse1 = 30, pulse2 = 60;
    int64_t separation = 1000000;
    if (!strcmp(mode, "repeatcut"))
    {
        first = 135; second = 0;
        pulse1 = 15; pulse2 = 75;
        separation = 2000000;
    }
    else if (!strcmp(mode, "firstcut"))
    {
        first = 15;
        pulse1 = 15;
        separation = 1500000;
    }
    else if (!strcmp(mode, "leadingcut"))
    {
        first = 57; second = 117;
        pulse1 = 33; pulse2 = 78;
        separation = 1500000;
    }
    else if (!strcmp(mode, "gapcut"))
        separation += 1000000;

    unsigned n = atomic_load(&nframes);
    if (n != 90 || atomic_load(&bad_pictures))
    {
        fprintf(stderr, "cut: %u frames, %u corrupt (expected 90/0)\n",
                n, atomic_load(&bad_pictures));
        return false;
    }
    for (unsigned i = 0; i < n; ++i)
    {
        int expected = i < 45 ? first + (int)i : second + (int)i - 45;
        if (frames[i] != expected)
        {
            fprintf(stderr, "cut frame %u: %d != %d\n", i, frames[i], expected);
            return false;
        }
    }

    bool aligned1 = false, aligned2 = false;
    unsigned count = atomic_load(&npulses);
    for (unsigned i = 0; i < count; ++i)
    {
        aligned1 |= llabs(pulses[i] - dates[pulse1]) < 60000;
        aligned2 |= llabs(pulses[i] - dates[pulse2]) < 60000;
    }
    printf("cut inner audio marks aligned: %d/%d\n", aligned1, aligned2);
    if (!aligned1 || !aligned2 ||
        llabs(dates[pulse2] - dates[pulse1] - separation) > 80000)
        return false;
    /* A decoder needing a future packet must still drain the old edit
     * before the empty interval. The renderer's own future-frame issue
     * is independent of this check. */
    if (!strcmp(mode, "gapcut") && dates[44] - dates[43] > 150000)
        return false;
    return true;
}

static void ErrorDialog(void *opaque, const char *title, const char *text)
{
    (void)opaque; (void)text;
    if (!strcmp(title, "Recording unavailable"))
        atomic_store(&record_denied, true);
}

static void RecordingChanged(void *opaque, bool recording, const char *path)
{
    (void)opaque; (void)path;
    if (recording)
        atomic_store(&recorded, true);
}

int main(int argc, char **argv)
{
    const bool recordguard = argc == 4 && !strcmp(argv[2], "recordguard");
    if (argc != 3 && !recordguard)
        return 2;
    const char *args[] = { "--ignore-config", "--no-media-library",
        "--no-plugins-cache", "--dec-dev=none", "--no-drop-late-frames",
        "--file-caching=1000", "--quiet", "--mp4-decode-edit-windows" };
    libvlc_instance_t *vlc = libvlc_new(sizeof(args) / sizeof(*args), args);
    if (!vlc)
        return 2;
    const struct libvlc_media_player_cbs cbs = { .on_recording_changed = RecordingChanged };
    libvlc_dialog_set_error_callback(vlc, ErrorDialog, NULL);
    libvlc_media_player_t *mp = libvlc_media_player_new(vlc, &cbs, NULL);
    libvlc_media_t *media = libvlc_media_new_path(argv[1]);
    if (!mp || !media)
        return 2;
    libvlc_video_set_callbacks(mp, Lock, NULL, Display, NULL);
    libvlc_video_set_format(mp, "I420", W, H, W);
    libvlc_audio_set_callbacks(mp, Audio, NULL, NULL, NULL, NULL, NULL);
    libvlc_audio_set_format(mp, "S16N", 48000, 1);
    libvlc_media_player_set_media(mp, media);
    bool ok = libvlc_media_player_play(mp) == 0;
    if (ok && !strcmp(argv[2], "stepcut"))
    {
        ok = WaitObserved(38);
        libvlc_media_player_set_pause(mp, 1);
        usleep(500000);
        int current = atomic_load(&last);
        ok = ok && current >= 38 && current < 45;
        while (ok && current < 135)
        {
            int next = current == 44 ? 135 : current + 1;
            libvlc_media_player_next_frame(mp);
            ok = WaitFrame(next);
            current = next;
        }
        if (ok)
        {
            libvlc_media_player_previous_frame(mp);
            ok = WaitFrame(44);
        }
        if (ok)
        {
            libvlc_media_player_next_frame(mp);
            ok = WaitFrame(135);
        }
    }
    else if (ok && recordguard)
    {
        ok = WaitFrame(15);
        if (ok)
            libvlc_media_player_record(mp, true, argv[3]);
        for (unsigned i = 0; i < 200 && !atomic_load(&record_denied); ++i)
            usleep(5000);
        ok = ok && atomic_load(&record_denied) && !atomic_load(&recorded)
             && WaitFrame(150);
    }
    else if (ok && !strcmp(argv[2], "seekcut"))
    {
        ok = WaitObserved(30) && Seek(mp, 1750, atomic_load(&last), 142) &&
             WaitObserved(150) && Seek(mp, 250, atomic_load(&last), 7);
    }
    else if (ok && !strcmp(argv[2], "seek"))
    {
        ok = WaitFrame(30) && Seek(mp, 2500, 30, 120) &&
             WaitFrame(130) && Seek(mp, 3500, 130, 135) &&
             WaitFrame(145) && Seek(mp, 1000, 145, 30);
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
        if (!strcmp(argv[2], "hashbase"))
            ok = ok && atomic_load(&nframes) == 240 && !atomic_load(&bad_pictures);
        else if (strstr(argv[2], "cut"))
            ok = ok && CheckCut(argv[2]);
        else
            ok = ok && CheckPlayback(!strcmp(argv[2], "repeat") ||
                                 !strcmp(argv[2], "leading"),
                                 !strcmp(argv[2], "gap"), 60);
    }
    if (ok && (!strcmp(argv[2], "hashbase") ||
               (strstr(argv[2], "cut") && strcmp(argv[2], "seekcut") &&
                strcmp(argv[2], "stepcut"))))
        for (unsigned i = 0; i < atomic_load(&nframes); ++i)
            printf("HASH %d %016llx\n", frames[i], (unsigned long long)hashes[i]);
    libvlc_media_player_stop_async(mp);
    libvlc_media_player_release(mp);
    libvlc_media_release(media);
    libvlc_release(vlc);
    if (ok)
        puts("PASS edit-list pictures and audio");
    return !ok;
}
