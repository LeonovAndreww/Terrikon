// SPDX-License-Identifier: LGPL-2.1-or-later

#include "../../libvlc/test.h"
#include "../../../lib/libvlc_internal.h"

#include <vlc_input_item.h>
#include <vlc_player.h>
#include <vlc_playlist.h>

struct playback_wait
{
    vlc_cond_t changed;
    input_item_t *expected;
    unsigned media_changes;
    bool unexpected;
    bool stopped;
};

static void
on_media(vlc_player_t *player, input_item_t *media, void *data)
{
    VLC_UNUSED(player);
    struct playback_wait *wait = data;
    wait->media_changes++;
    if (media != wait->expected)
    {
        if (media)
        {
            char *name = input_item_GetName(media);
            test_log("unexpected media: %s\n", name ? name : "(unnamed)");
            free(name);
        }
        wait->unexpected = true;
    }
    vlc_cond_signal(&wait->changed);
}

static void
on_state(vlc_player_t *player, enum vlc_player_state state, void *data)
{
    VLC_UNUSED(player);
    struct playback_wait *wait = data;
    if (state == VLC_PLAYER_STATE_STOPPED)
        wait->stopped = true;
    vlc_cond_signal(&wait->changed);
}

static void
assert_playing(vlc_player_t *player, struct playback_wait *wait,
               unsigned change_count)
{
    while (!wait->unexpected && !wait->stopped
        && (wait->media_changes < change_count
         || vlc_player_GetCurrentMedia(player) != wait->expected
         || vlc_player_GetState(player) != VLC_PLAYER_STATE_PLAYING))
        vlc_player_CondWait(player, &wait->changed);

    assert(!wait->unexpected && !wait->stopped);
    assert(wait->media_changes == change_count);
    assert(vlc_player_GetCurrentMedia(player) == wait->expected);
    assert(vlc_player_GetState(player) == VLC_PLAYER_STATE_PLAYING);
}

enum scenario
{
    REMOVE_GROUP,
    NEXT_THEN_EDIT,
    NEXT_THEN_MOVE,
    NEXT_TWICE,
    REMOVE_PENDING_TARGET,
    STOP_ON_EOF_THEN_EDIT,
    NATURAL_EOF,
    RESTART_THEN_EDIT,
    CLEAR_PENDING,
    SET_NEXT_EXPLICITLY,
};

static void
test_transition(vlc_object_t *obj, enum scenario scenario)
{
    static const struct vlc_player_cbs callbacks = {
        .on_current_media_changed = on_media,
        .on_state_changed = on_state,
    };
    static const char *const names[] = { "A", "B", "C", "D", "E", "F" };
    static const char long_uri[] =
        "mock://length=60000000;audio_track_count=1;"
        "can_control_pace=false;pts_delay=0;audio_sample_length=20000";
    static const char short_uri[] =
        "mock://length=1200000;audio_track_count=1;"
        "can_control_pace=false;pts_delay=0;audio_sample_length=20000";
    input_item_t *items[ARRAY_SIZE(names)];
    for (size_t i = 0; i < ARRAY_SIZE(items); ++i)
    {
        const char *uri = scenario == NATURAL_EOF && i == 2 ? short_uri
                                                           : long_uri;
        items[i] = input_item_New(uri, names[i]);
        assert(items[i]);
    }

    vlc_playlist_t *playlist =
        vlc_playlist_New(obj, VLC_PLAYLIST_PREPARSING_DISABLED, 0, 0);
    assert(playlist);
    vlc_playlist_Lock(playlist);
    vlc_player_t *player = vlc_playlist_GetPlayer(playlist);
    struct playback_wait wait = { .expected = items[2] };
    vlc_cond_init(&wait.changed);
    vlc_player_listener_id *listener =
        vlc_player_AddListener(player, &callbacks, &wait);
    assert(listener);

    assert(vlc_playlist_Append(playlist, items, ARRAY_SIZE(items))
           == VLC_SUCCESS);
    unsigned change_count = wait.media_changes + 1;
    assert(vlc_playlist_PlayAt(playlist, 2) == VLC_SUCCESS);
    assert_playing(player, &wait, change_count);
    change_count++;
    assert(vlc_player_GetNextMedia(player) == items[3]);

    /* Keep the shared lock across the edit and the transition request.
     * The outgoing input cannot report completion between these actions. */
    switch (scenario)
    {
        case REMOVE_GROUP:
        {
            vlc_playlist_item_t *removed[] = {
                vlc_playlist_Get(playlist, 0),
                vlc_playlist_Get(playlist, 2),
            };
            wait.expected = items[3];
            assert(vlc_playlist_RequestRemove(playlist, removed,
                                              ARRAY_SIZE(removed), 0)
                   == VLC_SUCCESS);
            assert(vlc_playlist_Count(playlist) == 4);
            break;
        }
        case NEXT_THEN_EDIT:
        case NEXT_THEN_MOVE:
        case NEXT_TWICE:
        case REMOVE_PENDING_TARGET:
        case STOP_ON_EOF_THEN_EDIT:
        case CLEAR_PENDING:
        case SET_NEXT_EXPLICITLY:
            wait.expected = items[3];
            assert(vlc_playlist_Next(playlist) == VLC_SUCCESS);
            if (scenario == NEXT_TWICE)
            {
                wait.expected = items[4];
                assert(vlc_playlist_Next(playlist) == VLC_SUCCESS);
            }
            if (scenario == REMOVE_PENDING_TARGET)
            {
                wait.expected = items[4];
                vlc_playlist_Remove(playlist, 3, 1);
            }
            else if (scenario == NEXT_THEN_MOVE)
                vlc_playlist_Move(playlist, 0, 1, ARRAY_SIZE(items) - 1);
            else if (scenario == CLEAR_PENDING)
            {
                wait.expected = NULL;
                vlc_playlist_Clear(playlist);
                assert(vlc_playlist_Count(playlist) == 0);
            }
            else if (scenario == SET_NEXT_EXPLICITLY)
            {
                /* Preserve the public player setter's existing semantics. */
                wait.expected = items[4];
                vlc_player_SetNextMedia(player, wait.expected);
            }
            else
            {
                if (scenario == STOP_ON_EOF_THEN_EDIT)
                    vlc_playlist_SetMediaStoppedAction(playlist,
                        VLC_PLAYLIST_MEDIA_STOPPED_STOP);
                vlc_playlist_Remove(playlist, 0, 1);
            }
            break;

        case NATURAL_EOF:
            wait.expected = items[4];
            vlc_playlist_Remove(playlist, 3, 1);
            /* An automatic successor should still be replaced immediately. */
            assert(vlc_player_GetCurrentMedia(player) == items[2]);
            break;

        case RESTART_THEN_EDIT:
            assert(vlc_player_Stop(player) == VLC_SUCCESS);
            assert(vlc_player_Start(player) == VLC_SUCCESS);
            vlc_playlist_Remove(playlist, 0, 1);
            break;
    }

    input_item_t *pending = vlc_player_GetNextMedia(player);
    if (pending != wait.expected)
    {
        char *actual = pending ? input_item_GetName(pending) : NULL;
        char *expected = wait.expected ? input_item_GetName(wait.expected)
                                       : NULL;
        test_log("pending media: expected %s, got %s\n",
                 expected ? expected : "(none)", actual ? actual : "(none)");
        free(actual);
        free(expected);
    }
    assert(pending == wait.expected);

    if (wait.expected)
    {
        /* A restart can still report PLAYING for the same item while its
         * previous input is draining. Wait for the actual media callback. */
        assert_playing(player, &wait, change_count);
        unsigned expected_index = 0;
        while (items[expected_index] != wait.expected)
            expected_index++;
        input_item_t *automatic_next = scenario == STOP_ON_EOF_THEN_EDIT
                                     ? NULL : items[expected_index + 1];
        assert(vlc_player_GetNextMedia(player) == automatic_next);
    }
    else
    {
        while (!wait.unexpected
            && (!wait.stopped || wait.media_changes < change_count))
            vlc_player_CondWait(player, &wait.changed);
        assert(!wait.unexpected && wait.media_changes == change_count);
        assert(vlc_player_GetCurrentMedia(player) == NULL);
        assert(vlc_playlist_GetCurrentIndex(playlist) == -1);
    }

    vlc_player_RemoveListener(player, listener);
    vlc_playlist_Unlock(playlist);
    vlc_playlist_Delete(playlist);
    for (size_t i = 0; i < ARRAY_SIZE(items); ++i)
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
    for (enum scenario scenario = REMOVE_GROUP;
         scenario <= SET_NEXT_EXPLICITLY; ++scenario)
    {
        test_log("playlist transition scenario %d\n", scenario);
        test_transition(VLC_OBJECT(vlc->p_libvlc_int), scenario);
    }
    libvlc_release(vlc);
    return 0;
}
