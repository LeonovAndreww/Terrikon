/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Steps back in a real file: FILE LENGTH_MS [start-time|middle]. The
 * video must have 25 frames per second and last until the end. */
#include <vlc_common.h>
#include <vlc_player.h>
#include <vlc_input_item.h>
#include <vlc_url.h>
#include <vlc/vlc.h>
#include "../../lib/libvlc_internal.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>

#define FRAME_MS 40
#define CHECK(cond, ...) do { if (!(cond)) { \
    printf("FAILED: "); printf(__VA_ARGS__); putchar('\n'); failed = true; } } while (0)

static vlc_cond_t wait = VLC_STATIC_COND;
static unsigned status_count;
static int last_status;
static vlc_tick_t last_time;
static bool failed;

static void OnState(vlc_player_t *player, enum vlc_player_state state, void *data)
{
    (void)player; (void)state; (void)data;
    vlc_cond_signal(&wait);
}

static void OnStatus(vlc_player_t *player, int status, void *data)
{
    (void)player; (void)data;
    last_status = status;
    status_count++;
    vlc_cond_signal(&wait);
}

static void OnPosition(vlc_player_t *player, vlc_tick_t time, double pos, void *data)
{
    (void)player; (void)pos; (void)data;
    last_time = time;
    vlc_cond_signal(&wait);
}

static const struct vlc_player_cbs cbs = {
    .on_state_changed = OnState,
    .on_prev_frame_status = OnStatus,
    .on_position_changed = OnPosition,
};

/* Waits with the player locked; false after 30 s, for a loaded machine */
#define WAIT(player, cond) ({ \
    const vlc_tick_t deadline = vlc_tick_now() + VLC_TICK_FROM_SEC(30); \
    while (!(cond) && vlc_player_CondTimedwait(player, &wait, deadline) == 0); \
    (cond); })

static int vlc_player_CondTimedwait(vlc_player_t *player, vlc_cond_t *cond,
                                    vlc_tick_t deadline)
{
    /* The player only offers an endless wait */
    (void)cond;
    vlc_player_Unlock(player);
    vlc_tick_wait(vlc_tick_now() + VLC_TICK_FROM_MS(5));
    vlc_player_Lock(player);
    return vlc_tick_now() >= deadline;
}

static int At(vlc_player_t *player)
{
    return MS_FROM_VLC_TICK(vlc_player_GetTime(player));
}

/* Every request is answered, and moves the picture shown by one frame */
static void StepBack(vlc_player_t *player, unsigned count, int expected)
{
    const unsigned before = status_count;
    for (unsigned i = 0; i < count; ++i)
        vlc_player_PreviousVideoFrame(player);
    WAIT(player, status_count >= before + count);
    CHECK(status_count == before + count, "%u answers to %u requests",
          status_count - before, count);
    CHECK(last_status == 0, "status %d", last_status);
    WAIT(player, abs(At(player) - expected) <= 2);
    CHECK(abs(At(player) - expected) <= 2, "at %d ms, not %d",
          At(player), expected);
}

int main(int argc, char *argv[])
{
    const bool middle = argc == 4 && !strcmp(argv[3], "middle");
    const bool start = argc == 4 && !middle;
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc != 3 && argc != 4)
        return 2;
    /* The time shown counts from the start time */
    const int end = atoi(argv[2]) - FRAME_MS - (start ? 4000 : 0);
    const char *args[] = { "--ignore-config", "--no-media-library",
        "--no-plugins-cache", "--vout=vdummy", "--aout=adummy",
        "--avcodec-hw=none", "--dec-dev=none", "--file-caching=1000",
        getenv("VERBOSE") ? "-vv" : "--quiet" };
    libvlc_instance_t *vlc = libvlc_new(ARRAY_SIZE(args), args);
    if (vlc == NULL)
        return 2;
    char *mrl = vlc_path2uri(argv[1], NULL);
    vlc_player_t *player = vlc_player_New(VLC_OBJECT(vlc->p_libvlc_int),
                                          VLC_PLAYER_LOCK_NORMAL);
    vlc_player_Lock(player);
    vlc_player_listener_id *listener = vlc_player_AddListener(player, &cbs, NULL);
    if (listener == NULL)
    {
        vlc_player_Unlock(player);
        vlc_player_Delete(player);
        free(mrl);
        libvlc_release(vlc);
        return 2;
    }
    vlc_player_SetPlayAndPause(player, true);
    input_item_t *item = input_item_New(mrl, "file");
    if (start)
        input_item_AddOption(item, "start-time=4", VLC_INPUT_OPTION_TRUSTED);
    vlc_player_SetCurrentMedia(player, item);
    vlc_player_Start(player);
    if (middle)
    {
        CHECK(WAIT(player, At(player) >= 4000), "4 s were not reached");
        vlc_player_Pause(player);
        WAIT(player, vlc_player_GetState(player) == VLC_PLAYER_STATE_PAUSED);
        vlc_player_PreviousVideoFrame(player);
        CHECK(WAIT(player, status_count > 0), "no answer to the first request");
        /* The first step tells where the pictures are */
        vlc_player_Unlock(player);
        vlc_tick_wait(vlc_tick_now() + VLC_TICK_FROM_SEC(1));
        vlc_player_Lock(player);
        const int first = At(player);
        for (int i = 1; i <= 30; ++i)
            StepBack(player, 1, first - i * FRAME_MS);
        goto end;
    }
    if (!start)
    {
        CHECK(WAIT(player, last_time != VLC_TICK_INVALID), "nothing was played");
        vlc_player_SetPosition(player, .7);
    }
    CHECK(WAIT(player, vlc_player_IsPausedAtEof(player)), "the end was not reached");

    /* The first step tells where the pictures are exactly */
    vlc_player_PreviousVideoFrame(player);
    CHECK(WAIT(player, status_count > 0), "no answer to the first request");
    WAIT(player, abs(At(player) - (end - FRAME_MS)) <= FRAME_MS / 2);
    const int first = At(player);
    CHECK(abs(first - (end - FRAME_MS)) <= FRAME_MS / 2 + 5,
          "first step to %d ms", first);
    StepBack(player, 1, first - FRAME_MS);
    StepBack(player, 1, first - 2 * FRAME_MS);
    StepBack(player, 4, first - 6 * FRAME_MS);

    /* Playing goes on from there */
    vlc_player_Resume(player);
    WAIT(player, vlc_player_GetState(player) == VLC_PLAYER_STATE_PLAYING);
    int lowest = INT_MAX;
    WAIT(player, (lowest = __MIN(lowest, At(player)),
                  vlc_player_IsPausedAtEof(player)));
    CHECK(vlc_player_IsPausedAtEof(player), "the end was not reached again");
    CHECK(lowest >= first - 7 * FRAME_MS - 2,
          "went on from %d ms, not %d", lowest, first - 6 * FRAME_MS);

end:
    vlc_player_Stop(player);
    WAIT(player, vlc_player_GetState(player) == VLC_PLAYER_STATE_STOPPED);
    vlc_player_RemoveListener(player, listener);
    vlc_player_Unlock(player);
    vlc_player_Delete(player);
    input_item_Release(item);
    free(mrl);
    libvlc_release(vlc);
    if (!failed)
        puts("ok");
    return failed;
}
