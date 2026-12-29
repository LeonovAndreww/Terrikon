// SPDX-License-Identifier: LGPL-2.1-or-later

#include "../../libvlc/test.h"
#include "../../../lib/libvlc_internal.h"

#include <vlc_input_item.h>
#include <vlc_player.h>
#include <vlc_playlist.h>

struct trace
{
    vlc_cond_t changed;
    input_item_t *opened[4];
    size_t opened_count;
    input_item_t *pending_at_order_change;
    bool saw_order_change;
    bool stopped;
};

static void
media_changed(vlc_player_t *player, input_item_t *media, void *opaque)
{
    VLC_UNUSED(player);
    struct trace *trace = opaque;
    assert(trace->opened_count < ARRAY_SIZE(trace->opened));
    trace->opened[trace->opened_count++] = media;
    vlc_cond_signal(&trace->changed);
}

static void
state_changed(vlc_player_t *player, enum vlc_player_state state, void *opaque)
{
    VLC_UNUSED(player);
    struct trace *trace = opaque;
    if (state == VLC_PLAYER_STATE_STOPPED)
        trace->stopped = true;
    vlc_cond_signal(&trace->changed);
}

static void
order_changed(vlc_playlist_t *playlist, enum vlc_playlist_playback_order order,
              void *opaque)
{
    VLC_UNUSED(order);
    struct trace *trace = opaque;
    trace->saw_order_change = true;
    trace->pending_at_order_change =
        vlc_player_GetNextMedia(vlc_playlist_GetPlayer(playlist));
}

static void
assert_opened(vlc_player_t *player, struct trace *trace, size_t count,
              input_item_t *media)
{
    while (!trace->stopped
        && (trace->opened_count < count
         || vlc_player_GetState(player) != VLC_PLAYER_STATE_PLAYING))
        vlc_player_CondWait(player, &trace->changed);
    assert(!trace->stopped);
    assert(trace->opened_count == count);
    assert(trace->opened[count - 1] == media);
    assert(vlc_player_GetCurrentMedia(player) == media);
}

enum scenario
{
    TURN_OFF_MID_TRACK,
    TURN_OFF_AT_TAIL,
    TURN_ON_AT_TAIL,
    TURN_ON_THEN_NEXT,
    TURN_OFF_DURING_SWITCH,
    TURN_ON_DURING_SWITCH,
    TURN_ON_DURING_CLEAR,
    REPEAT_ONE,
    REPEAT_ALL_ONE_ITEM,
    RESTART_DURING_ORDER_CHANGE,
    AUTOPLAY_OFF,
    STAY_STOPPED_DURING_ORDER_CHANGE,
    MANUAL_NEXT_AFTER_STOP,
};

static void
test_order(vlc_object_t *obj, enum scenario scenario)
{
    static const struct vlc_player_cbs player_callbacks = {
        .on_current_media_changed = media_changed,
        .on_state_changed = state_changed,
    };
    static const struct vlc_playlist_callbacks playlist_callbacks = {
        .on_playback_order_changed = order_changed,
    };
    const size_t length = scenario == REPEAT_ALL_ONE_ITEM ? 1 : 5;
    const size_t current = length == 1 ? 0
                         : scenario == TURN_OFF_AT_TAIL
                        || scenario == TURN_ON_AT_TAIL
                        || scenario == TURN_ON_THEN_NEXT ? 4 : 1;
    input_item_t *items[5];
    for (size_t i = 0; i < length; ++i)
    {
        char name[] = { (char) ('A' + i), 0 };
        const char *uri = i == current
            ? "mock://length=1000000;audio_track_count=1;"
              "can_control_pace=false;pts_delay=0;audio_sample_length=20000"
            : "mock://length=10000000;audio_track_count=1;"
              "can_control_pace=false;pts_delay=0;audio_sample_length=20000";
        items[i] = input_item_New(uri, name);
        assert(items[i]);
    }

    vlc_playlist_t *playlist =
        vlc_playlist_New(obj, VLC_PLAYLIST_PREPARSING_DISABLED, 0, 0);
    assert(playlist);
    vlc_playlist_Lock(playlist);
    vlc_player_t *player = vlc_playlist_GetPlayer(playlist);
    struct trace trace = { 0 };
    vlc_cond_init(&trace.changed);
    vlc_player_listener_id *listener =
        vlc_player_AddListener(player, &player_callbacks, &trace);
    vlc_playlist_listener_id *orders =
        vlc_playlist_AddListener(playlist, &playlist_callbacks, &trace, false);
    assert(listener && orders);
    assert(vlc_playlist_Append(playlist, items, length) == VLC_SUCCESS);
    if (scenario == REPEAT_ONE)
        vlc_playlist_SetPlaybackRepeat(playlist, VLC_PLAYLIST_PLAYBACK_REPEAT_CURRENT);
    if (scenario == REPEAT_ALL_ONE_ITEM)
        vlc_playlist_SetPlaybackRepeat(playlist, VLC_PLAYLIST_PLAYBACK_REPEAT_ALL);
    if (scenario == AUTOPLAY_OFF)
        vlc_playlist_SetMediaStoppedAction(playlist, VLC_PLAYLIST_MEDIA_STOPPED_STOP);

    const bool turning_off = scenario == TURN_OFF_MID_TRACK
                          || scenario == TURN_OFF_AT_TAIL
                          || scenario == TURN_OFF_DURING_SWITCH;
    if (turning_off)
        vlc_playlist_SetPlaybackOrder(playlist, VLC_PLAYLIST_PLAYBACK_ORDER_RANDOM);
    assert(vlc_playlist_PlayAt(playlist, current) == VLC_SUCCESS);
    assert_opened(player, &trace, 1, items[current]);

    input_item_t *expected = NULL;
    if (scenario == TURN_OFF_MID_TRACK)
    {
        /* Supply a known random choice if the sampled one happens to be C.
         * This keeps the stale-preload regression deterministic. */
        if (vlc_player_GetNextMedia(player) == items[2])
            vlc_player_SetNextMedia(player, items[4]);
        assert(vlc_player_GetNextMedia(player) != items[2]);
        expected = items[2];
    }
    else if (scenario == TURN_OFF_AT_TAIL)
        assert(vlc_player_GetNextMedia(player) != NULL);
    else if (scenario == TURN_OFF_DURING_SWITCH || scenario == TURN_ON_DURING_SWITCH)
    {
        expected = items[3];
        assert(vlc_playlist_GoTo(playlist, 3) == VLC_SUCCESS);
        assert(vlc_player_GetCurrentMedia(player) == items[current]);
    }
    else if (scenario == TURN_ON_DURING_CLEAR)
    {
        assert(vlc_playlist_GoTo(playlist, -1) == VLC_SUCCESS);
        assert(vlc_player_GetCurrentMedia(player) == items[current]);
        assert(vlc_player_GetNextMedia(player) == NULL);
    }
    else if (scenario == REPEAT_ONE || scenario == REPEAT_ALL_ONE_ITEM)
        expected = items[current];
    else if (scenario == RESTART_DURING_ORDER_CHANGE
          || scenario == STAY_STOPPED_DURING_ORDER_CHANGE
          || scenario == MANUAL_NEXT_AFTER_STOP)
    {
        assert(vlc_player_Stop(player) == VLC_SUCCESS);
        expected = items[current];
    }

    trace.saw_order_change = false;
    vlc_playlist_SetPlaybackOrder(playlist, turning_off
        ? VLC_PLAYLIST_PLAYBACK_ORDER_NORMAL : VLC_PLAYLIST_PLAYBACK_ORDER_RANDOM);
    assert(trace.saw_order_change);
    input_item_t *pending = vlc_player_GetNextMedia(player);
    assert(trace.pending_at_order_change == pending);
    if (scenario == STAY_STOPPED_DURING_ORDER_CHANGE
     || scenario == MANUAL_NEXT_AFTER_STOP)
    {
        /* Changing mode must not open a different item behind a manual Stop.
         * Wait until teardown has completed, then start the selected item. */
        assert(pending && pending != expected);
        while (!trace.stopped)
            vlc_player_CondWait(player, &trace.changed);
        assert(trace.opened_count == 1);
        assert(vlc_player_GetCurrentMedia(player) == expected);
        assert(vlc_player_GetNextMedia(player) == pending);
        if (scenario == MANUAL_NEXT_AFTER_STOP)
        {
            /* Next opens synchronously after teardown; the media callback
             * must not independently advance the shuffle cursor. */
            assert(vlc_playlist_Next(playlist) == VLC_SUCCESS);
            assert(trace.opened_count == 2 && trace.opened[1] == pending);
            assert(vlc_player_GetCurrentMedia(player) == pending);
            assert(vlc_player_GetNextMedia(player) != pending);
            assert(vlc_playlist_Prev(playlist) == VLC_SUCCESS);
            while (trace.opened_count < 3)
                vlc_player_CondWait(player, &trace.changed);
            assert(trace.opened[2] == expected);
            assert(vlc_player_GetNextMedia(player) == pending);
            assert(vlc_player_Start(player) == VLC_SUCCESS);
            trace.stopped = false;
            assert_opened(player, &trace, 4, pending);
        }
        else
        {
            assert(vlc_player_Start(player) == VLC_SUCCESS);
            trace.stopped = false;
            assert_opened(player, &trace, 2, pending);
        }
        goto cleanup;
    }
    if (scenario == RESTART_DURING_ORDER_CHANGE)
    {
        assert(pending && pending != expected);
        assert(vlc_player_Start(player) == VLC_SUCCESS);
        pending = vlc_player_GetNextMedia(player);
    }
    if (scenario == TURN_ON_AT_TAIL || scenario == TURN_ON_THEN_NEXT)
    {
        assert(pending && pending != items[current]);
        expected = pending;
        if (scenario == TURN_ON_THEN_NEXT)
            assert(vlc_playlist_Next(playlist) == VLC_SUCCESS);
    }
    if (pending != expected)
    {
        char *old_name = pending ? input_item_GetName(pending) : NULL;
        char *new_name = expected ? input_item_GetName(expected) : NULL;
        test_log("expected next %s, got %s\n",
                 new_name ? new_name : "(none)", old_name ? old_name : "(none)");
        free(old_name);
        free(new_name);
    }
    assert(pending == expected);

    if (expected)
    {
        assert_opened(player, &trace, 2, expected);
        if (scenario == TURN_OFF_DURING_SWITCH)
            assert(vlc_player_GetNextMedia(player) == items[4]);
        else if (scenario == TURN_ON_DURING_SWITCH)
        {
            assert(vlc_player_GetNextMedia(player));
            assert(vlc_player_GetNextMedia(player) != expected);
        }
    }
    else
    {
        const size_t count = scenario == TURN_ON_DURING_CLEAR ? 2 : 1;
        while (!trace.stopped || trace.opened_count < count)
            vlc_player_CondWait(player, &trace.changed);
        assert(trace.opened_count == count);
        assert(vlc_player_GetState(player) == VLC_PLAYER_STATE_STOPPED);
        assert(vlc_player_GetCurrentMedia(player) ==
               (scenario == TURN_ON_DURING_CLEAR ? NULL : items[current]));
    }

cleanup:
    vlc_playlist_RemoveListener(playlist, orders);
    vlc_player_RemoveListener(player, listener);
    vlc_playlist_Unlock(playlist);
    vlc_playlist_Delete(playlist);
    for (size_t i = 0; i < length; ++i)
        input_item_Release(items[i]);
}

int
main(void)
{
    test_init();
    const char *args[] = {
        "--ignore-config", "--no-media-library", "--no-video",
        "--aout=adummy", "--codec=araw", "--clock-master=monotonic",
    };
    libvlc_instance_t *vlc = libvlc_new(ARRAY_SIZE(args), args);
    assert(vlc);
    for (enum scenario scenario = TURN_OFF_MID_TRACK;
         scenario <= MANUAL_NEXT_AFTER_STOP; ++scenario)
    {
        test_log("shuffle transition scenario %d\n", scenario);
        test_order(VLC_OBJECT(vlc->p_libvlc_int), scenario);
    }
    libvlc_release(vlc);
    return 0;
}
