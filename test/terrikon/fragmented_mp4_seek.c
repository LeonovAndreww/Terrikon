/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Check real decoded luma markers after a seek, not the reported clock. */
#include <vlc/vlc.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>

#define WIDTH 320
#define HEIGHT 180

_Alignas(32) static unsigned char planes[3][WIDTH * HEIGHT];
static atomic_int frame = -1;
static atomic_uint invalid;
static atomic_int first, origin;
static atomic_bool seeking;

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
    {
        for (unsigned row = 1; row <= 3; ++row)
        {
            const int v = planes[0][row * (HEIGHT / 4) * WIDTH + bit * 40 + 20];
            if (row == 1 && v > 120)
                id |= 1 << bit;
            if ((abs(v - 32) > 18 && abs(v - 208) > 18) ||
                ((v > 120) != !!(id & (1 << bit))))
                bad = true;
        }
    }
    if (bad || id >= 240)
        atomic_fetch_add(&invalid, 1);
    atomic_store(&frame, id);
    if (atomic_load(&seeking) && abs(id - atomic_load(&origin)) > 4)
    {
        int unset = -1;
        atomic_compare_exchange_strong(&first, &unset, id);
    }
}

static bool WaitForFrame(int target)
{
    for (unsigned i = 0; i < 1000; ++i)
    {
        if (atomic_load(&invalid))
            return false;
        if (atomic_load(&frame) >= target)
            return true;
        usleep(10000);
    }
    return false;
}

static bool Seek(libvlc_media_player_t *mp, int ms, int expected, bool fast)
{
    atomic_store(&origin, atomic_load(&frame));
    atomic_store(&first, -1);
    atomic_store(&seeking, true);
    if (libvlc_media_player_set_time(mp, (libvlc_time_t)ms * 1000, fast) != 0)
        return false;
    for (unsigned i = 0; i < 1000 && atomic_load(&first) < 0 &&
         !atomic_load(&invalid); ++i)
        usleep(10000);
    const int actual = atomic_load(&first);
    bool ok = actual >= expected - 3 && actual <= expected + 3 &&
              !atomic_load(&invalid) && WaitForFrame(expected + 12);
    atomic_store(&seeking, false);
    printf("%s seek %d ms: first %d expected %d, bad pictures %u\n",
           fast ? "fast" : "accurate", ms, actual, expected,
           atomic_load(&invalid));
    return ok;
}

int main(int argc, char **argv)
{
    if (argc != 3)
        return 2;
    const bool fast = !strcmp(argv[2], "fast");
    const char *args[] = { "--ignore-config", "--no-media-library",
        "--no-plugins-cache", "--aout=adummy", "--dec-dev=none",
        "--file-caching=1000", "--quiet" };
    libvlc_instance_t *vlc = libvlc_new(sizeof(args) / sizeof(*args), args);
    if (!vlc)
        return 2;
    libvlc_media_player_t *mp = libvlc_media_player_new(vlc, NULL, NULL);
    libvlc_media_t *media = libvlc_media_new_path(argv[1]);
    if (!mp || !media)
        return 2;
    libvlc_video_set_callbacks(mp, Lock, NULL, Display, NULL);
    libvlc_video_set_format(mp, "I420", WIDTH, HEIGHT, WIDTH);
    libvlc_media_player_set_media(mp, media);
    bool ok = libvlc_media_player_play(mp) == 0 && WaitForFrame(35) &&
              Seek(mp, 4200, fast ? 120 : 126, fast) &&
              Seek(mp, 2200, fast ? 60 : 66, fast) &&
              Seek(mp, 5200, fast ? 120 : 156, fast);
    libvlc_media_player_stop_async(mp);
    libvlc_media_player_release(mp);
    libvlc_media_release(media);
    libvlc_release(vlc);
    if (ok && !atomic_load(&invalid))
        puts("PASS decoded seek markers");
    return !(ok && !atomic_load(&invalid));
}
