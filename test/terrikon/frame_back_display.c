/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Check the frame identity at the real vmem display callback, not clock time.
 * Each fixture frame encodes its number in eight vertical luma bars. */
#include "config.h"
#include <vlc_common.h>
#include <vlc_fixups.h>
#include <vlc_player.h>
#include <vlc/vlc.h>
#include "lib/media_player_internal.h"
#include <stdatomic.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>

#define WIDTH 320
#define HEIGHT 240
#define LAST_FRAME 149

_Alignas(32) static unsigned char planes[3][WIDTH * HEIGHT];
static atomic_int displayed = -1;
static atomic_uint display_count;
static bool diagnosed_invalid;
static atomic_int display_history[4096];
/* The player lock protects the status callbacks and their observations. */
static int statuses[512];
static unsigned status_count;

static void *Lock(void *opaque, void **buffers)
{
    (void)opaque;
    for (unsigned i = 0; i < ARRAY_SIZE(planes); ++i)
        buffers[i] = planes[i];
    return planes;
}

static void Display(void *opaque, void *id)
{
    (void)opaque;
    (void)id;
    int frame = 0;
    for (unsigned bit = 0; bit < 8; ++bit)
        if (planes[0][WIDTH * HEIGHT / 2 + (2 * bit + 1) * WIDTH / 16] > 120)
            frame |= 1 << bit;

    if (frame > LAST_FRAME && !diagnosed_invalid)
    {
        diagnosed_invalid = true;
        fprintf(stderr, "Invalid marker %d, luma samples (top/middle/bottom):", frame);
        for (unsigned row = 1; row <= 3; ++row)
        {
            fprintf(stderr, " [");
            for (unsigned bit = 0; bit < 8; ++bit)
                fprintf(stderr, "%s%u", bit ? "," : "",
                        planes[0][WIDTH * (HEIGHT * row / 4) +
                                  (2 * bit + 1) * WIDTH / 16]);
            fputc(']', stderr);
        }
        fputc('\n', stderr);
    }

    /* Repainting the same frame is not a new presentation. Publish the
     * history before its count and the current frame. */
    if (frame != atomic_load(&displayed))
    {
        unsigned n = atomic_load(&display_count);
        if (n < ARRAY_SIZE(display_history))
        {
            atomic_store(&display_history[n], frame);
            atomic_store(&display_count, n + 1);
        }
        atomic_store(&displayed, frame);
    }
}

static void OnStatus(vlc_player_t *player, int status, void *opaque)
{
    (void)player;
    (void)opaque;
    if (status_count < ARRAY_SIZE(statuses))
        statuses[status_count++] = status;
}

static const struct vlc_player_cbs cbs = {
    .on_prev_frame_status = OnStatus,
};

#define WAIT(cond) ({ \
    const vlc_tick_t deadline = vlc_tick_now() + VLC_TICK_FROM_SEC(8); \
    while (!(cond) && vlc_tick_now() < deadline) { \
        vlc_player_Unlock(player); \
        vlc_tick_wait(vlc_tick_now() + VLC_TICK_FROM_MS(5)); \
        vlc_player_Lock(player); \
    } \
    (cond); })

#define CHECK(cond, ...) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL: "); fprintf(stderr, __VA_ARGS__); \
        fprintf(stderr, " (display=%d, statuses=%u, last status=%d)\n", \
                atomic_load(&displayed), status_count, \
                status_count ? statuses[status_count - 1] : 999); \
        failed = true; goto end; \
    } \
} while (0)

int main(int argc, char **argv)
{
    if (argc != 3)
        return 2;
    const bool boundary = !strcmp(argv[2], "boundary");
    const bool middle_eof = !strcmp(argv[2], "middle-resume");
    const bool middle_reverse = !strcmp(argv[2], "middle");
    const bool middle = middle_reverse || middle_eof;
    if (!boundary && !middle && strcmp(argv[2], "eof"))
        return 2;

    bool failed = false;
    const char *args[] = { "--ignore-config", "--no-media-library",
        "--no-plugins-cache", "--aout=adummy", "--dec-dev=none",
        "--file-caching=1000", "--quiet" };
    libvlc_instance_t *vlc = libvlc_new(ARRAY_SIZE(args), args);
    if (!vlc)
        return 2;
    libvlc_media_player_t *mp = libvlc_media_player_new(vlc, NULL, NULL);
    if (!mp)
    {
        libvlc_release(vlc);
        return 2;
    }
    libvlc_video_set_callbacks(mp, Lock, NULL, Display, NULL);
    libvlc_video_set_format(mp, "I420", WIDTH, HEIGHT, WIDTH);
    libvlc_media_t *media = libvlc_media_new_path(argv[1]);
    if (!media)
    {
        libvlc_media_player_release(mp);
        libvlc_release(vlc);
        return 2;
    }
    libvlc_media_player_set_media(mp, media);
    vlc_player_t *player = mp->player;
    vlc_player_Lock(player);
    vlc_player_listener_id *listener = vlc_player_AddListener(player, &cbs, NULL);
    CHECK(listener, "listener registration");
    vlc_player_SetPlayAndPause(player, true);
    CHECK(vlc_player_Start(player) == VLC_SUCCESS, "player start");
    if (boundary || middle)
    {
        CHECK(WAIT(atomic_load(&displayed) >= (boundary ? 5 : 100)),
              "initial display target");
        vlc_player_Pause(player);
        CHECK(WAIT(vlc_player_GetState(player) == VLC_PLAYER_STATE_PAUSED),
              "pause");
        /* PAUSED announces player state before the display settles. Observe
         * the final paused picture rather than using the request-time frame. */
        vlc_player_Unlock(player);
        vlc_tick_wait(vlc_tick_now() + VLC_TICK_FROM_MS(500));
        vlc_player_Lock(player);
    }
    else
    {
        CHECK(WAIT(vlc_player_IsPausedAtEof(player)), "initial EOF");
        /* The last picture can still be on its way to the display */
        vlc_player_Unlock(player);
        vlc_tick_wait(vlc_tick_now() + VLC_TICK_FROM_MS(500));
        vlc_player_Lock(player);
    }

    const int start = atomic_load(&displayed);
    const unsigned serial = middle ? 30 : 2;
    printf("Initial displayed frame: %d\n", start);
    fflush(stdout);
    CHECK(start >= (int)serial && start <= LAST_FRAME, "invalid initial display");
    unsigned before = status_count;
    for (unsigned i = 1; i <= serial; ++i)
    {
        const unsigned first = atomic_load(&display_count);
        vlc_player_PreviousVideoFrame(player);
        CHECK(WAIT(status_count == before + i &&
                   atomic_load(&displayed) == start - (int)i),
              "serial step %u expected frame %d", i, start - (int)i);
        CHECK(statuses[before + i - 1] == 0, "serial status %u", i);
        CHECK(atomic_load(&display_count) == first + 1
           && atomic_load(&display_history[first]) == start - (int)i,
              "serial display sequence %u", i);
    }

    int current = atomic_load(&displayed);
    before = status_count;
    unsigned first_display = atomic_load(&display_count);
    const unsigned count = boundary ? (unsigned)current + 3 : 4;
    const unsigned expected_displays = boundary ? (unsigned)current : count;
    for (unsigned i = 0; i < count; ++i)
        vlc_player_PreviousVideoFrame(player);
    CHECK(WAIT(status_count == before + count &&
               atomic_load(&displayed) == current - (int)expected_displays),
          "batch %u from frame %d", count, current);
    CHECK(atomic_load(&display_count) == first_display + expected_displays,
          "unexpected number of distinct batch displays");
    for (unsigned i = 0; i < expected_displays; ++i)
        CHECK(atomic_load(&display_history[first_display + i]) == current - (int)i - 1,
              "batch display %u", i);
    for (unsigned i = 0; i < count; ++i)
        CHECK(statuses[before + i] == (i < expected_displays ? 0 : -EAGAIN),
              "batch status %u = %d", i, statuses[before + i]);
    printf("Serial and batch: %u responses, last displayed frame %d\n",
           serial + count, atomic_load(&displayed));

    if (middle_reverse)
    {
        puts("PASS displayed reverse frame identities and statuses");
        goto end;
    }

    current = atomic_load(&displayed);
    first_display = atomic_load(&display_count);
    vlc_player_Resume(player);
    CHECK(WAIT(atomic_load(&display_count) > first_display), "resume display");
    CHECK(atomic_load(&display_history[first_display]) == current + 1,
          "resume first changed display %d, expected %d",
          atomic_load(&display_history[first_display]), current + 1);
    if (!middle || middle_eof)
    {
        CHECK(WAIT(vlc_player_IsPausedAtEof(player)), "resume EOF");
        vlc_player_Unlock(player);
        vlc_tick_wait(vlc_tick_now() + VLC_TICK_FROM_MS(500));
        vlc_player_Lock(player);
        unsigned n = atomic_load(&display_count);
        int previous = current;
        printf("Resume displays:");
        for (unsigned i = first_display; i < n; ++i)
            printf(" %d", atomic_load(&display_history[i]));
        putchar('\n');
        for (unsigned i = first_display; i < n; ++i)
        {
            const int next = atomic_load(&display_history[i]);
            CHECK(next > previous && next <= LAST_FRAME,
                  "invalid or nonmonotonic resume frame %d after %d", next, previous);
            previous = next;
        }
        printf("Resume EOF last displayed frame: %d\n", previous);
    }
    puts("PASS displayed frame identities, statuses and resume");

end:
    if (failed)
    {
        fprintf(stderr, "Status responses:");
        for (unsigned i = 0; i < status_count; ++i)
            fprintf(stderr, " %d", statuses[i]);
        fprintf(stderr, "\nRecent distinct displays:");
        unsigned n = atomic_load(&display_count);
        for (unsigned i = n > 16 ? n - 16 : 0; i < n; ++i)
            fprintf(stderr, " %d", atomic_load(&display_history[i]));
        fputc('\n', stderr);
    }
    vlc_player_Stop(player);
    if (!WAIT(vlc_player_GetState(player) == VLC_PLAYER_STATE_STOPPED))
        failed = true;
    if (listener)
        vlc_player_RemoveListener(player, listener);
    vlc_player_Unlock(player);
    libvlc_media_release(media);
    libvlc_media_player_release(mp);
    libvlc_release(vlc);
    return failed;
}
