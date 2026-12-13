// SPDX-License-Identifier: LGPL-2.1-or-later

#include "../../libvlc/test.h"
#include "../lib/libvlc_internal.h"

#include <vlc_input_item.h>
#include <vlc_player.h>
#include <vlc_playlist.h>

struct playback_wait
{
    vlc_cond_t changed;
    bool stopped;
    input_item_t *expected;
    bool unexpected_media;
    bool require_stop;
    bool unexpected_playback;
};

static void
on_media_changed(vlc_player_t *player, input_item_t *media, void *data)
{
    VLC_UNUSED(player);
    struct playback_wait *wait = data;
    if (media && media != wait->expected)
        wait->unexpected_media = true;
    vlc_cond_signal(&wait->changed);
}

static void
on_state_changed(vlc_player_t *player, enum vlc_player_state state, void *data)
{
    VLC_UNUSED(player);
    struct playback_wait *wait = data;
    if (state == VLC_PLAYER_STATE_STOPPED)
        wait->stopped = true;
    if (wait->require_stop
     && (state == VLC_PLAYER_STATE_STARTED || state == VLC_PLAYER_STATE_PLAYING))
        wait->unexpected_playback = true;
    vlc_cond_signal(&wait->changed);
}

static void
on_position_changed(vlc_player_t *player, vlc_tick_t time, double pos,
                    void *data)
{
    VLC_UNUSED(player);
    VLC_UNUSED(time);
    VLC_UNUSED(pos);
    struct playback_wait *wait = data;
    vlc_cond_signal(&wait->changed);
}

static void
assert_playing(vlc_player_t *player, struct playback_wait *wait)
{
    const vlc_tick_t minimum_time = VLC_TICK_FROM_MS(50);
    while (!wait->stopped && !wait->unexpected_media
        && (vlc_player_GetState(player) != VLC_PLAYER_STATE_PLAYING
         || vlc_player_GetCurrentMedia(player) != wait->expected
         || vlc_player_GetTime(player) < minimum_time))
        vlc_player_CondWait(player, &wait->changed);

    assert(!wait->unexpected_media);
    assert(vlc_player_GetState(player) == VLC_PLAYER_STATE_PLAYING);
    assert(vlc_player_GetCurrentMedia(player) == wait->expected);
    assert(vlc_player_GetTime(player) >= minimum_time);
}

static void
test_remove_playing(vlc_object_t *obj, size_t total, size_t from, size_t count,
                    size_t playing, bool stop_during_switch)
{
    static const struct vlc_player_cbs callbacks = {
        .on_current_media_changed = on_media_changed,
        .on_state_changed = on_state_changed,
        .on_position_changed = on_position_changed,
    };
    input_item_t *items[6];
    assert(total <= ARRAY_SIZE(items));
    for (size_t i = 0; i < total; ++i)
    {
        /* Same URL and display name, but distinct playlist media identities. */
        items[i] = input_item_New("mock://length=60000000;audio_track_count=1;"
                                  "can_control_pace=false;pts_delay=0;"
                                  "audio_sample_length=20000", "track");
        assert(items[i]);
    }

    vlc_playlist_t *playlist =
        vlc_playlist_New(obj, VLC_PLAYLIST_PREPARSING_DISABLED, 0, 0);
    assert(playlist);
    vlc_playlist_Lock(playlist);
    vlc_player_t *player = vlc_playlist_GetPlayer(playlist);
    struct playback_wait wait = { .expected = items[playing] };
    vlc_cond_init(&wait.changed);
    vlc_player_listener_id *listener =
        vlc_player_AddListener(player, &callbacks, &wait);
    assert(listener);

    test_log("remove %zu at %zu from %zu, playing %zu\n",
             count, from, total, playing);
    assert(vlc_playlist_Append(playlist, items, total) == VLC_SUCCESS);
    assert(vlc_playlist_PlayAt(playlist, playing) == VLC_SUCCESS);
    assert_playing(player, &wait);
    test_log("original item reached playback\n");

    wait.stopped = false;
    wait.expected = from + count < total ? items[from + count] : NULL;
    wait.require_stop = stop_during_switch;
    vlc_playlist_Remove(playlist, from, count);
    assert(vlc_playlist_Count(playlist) == total - count);
    if (stop_during_switch)
    {
        assert(wait.expected);
        /* Keep the player lock: Stop must precede the asynchronous switch. */
        assert(vlc_player_Stop(player) == VLC_SUCCESS);
        assert(vlc_player_Stop(player) == VLC_EGENERIC);
        while (!wait.stopped && !wait.unexpected_media
              && !wait.unexpected_playback)
            vlc_player_CondWait(player, &wait.changed);
        assert(!wait.unexpected_media);
        assert(!wait.unexpected_playback);
        assert(vlc_player_GetState(player) == VLC_PLAYER_STATE_STOPPED);
        assert(vlc_player_GetCurrentMedia(player) == wait.expected);
        assert(vlc_playlist_GetCurrentIndex(playlist) == (ssize_t) from);
        wait.require_stop = false;
        wait.stopped = false;
        assert(vlc_playlist_Start(playlist) == VLC_SUCCESS);
        assert_playing(player, &wait);
    }
    else if (wait.expected)
    {
        assert_playing(player, &wait);
        assert(vlc_playlist_GetCurrentIndex(playlist) == (ssize_t) from);
    }
    else
    {
        while (!wait.stopped && !wait.unexpected_media)
            vlc_player_CondWait(player, &wait.changed);
        assert(!wait.unexpected_media);
        assert(vlc_player_GetState(player) == VLC_PLAYER_STATE_STOPPED);
        assert(vlc_player_GetCurrentMedia(player) == NULL);
        assert(vlc_playlist_GetCurrentIndex(playlist) == -1);
    }

    vlc_player_RemoveListener(player, listener);
    vlc_playlist_Unlock(playlist);
    vlc_playlist_Delete(playlist);
    for (size_t i = 0; i < total; ++i)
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
    vlc_object_t *obj = VLC_OBJECT(vlc->p_libvlc_int);

    test_remove_playing(obj, 3, 1, 1, 1, false); /* One surviving item. */
    test_remove_playing(obj, 2, 0, 1, 0, false); /* Successor becomes the head. */
    test_remove_playing(obj, 5, 1, 3, 2, false); /* Tail shorter than removed block. */
    test_remove_playing(obj, 5, 1, 2, 2, false); /* Tail as long as removed block. */
    test_remove_playing(obj, 6, 1, 2, 1, false); /* Tail longer than removed block. */
    test_remove_playing(obj, 3, 2, 1, 2, false); /* No successor. */
    test_remove_playing(obj, 3, 0, 3, 1, false); /* Empty queue. */

    test_remove_playing(obj, 3, 1, 1, 1, true); /* Stop before replacement. */

    libvlc_release(vlc);
    return 0;
}
