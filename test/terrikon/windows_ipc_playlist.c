/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../../src/win32/terrikon_ipc_playlist.h"
#include <assert.h>
#include <vlc_input_item.h>
#include <vlc_player.h>
#include <vlc_url.h>
#include <vlc_tick.h>

libvlc_int_t *libvlc_InternalCreate(void);
int libvlc_InternalInit(libvlc_int_t *, int, const char *[]);
void libvlc_InternalCleanup(libvlc_int_t *);
void libvlc_InternalDestroy(libvlc_int_t *);

/* The playlist lock must not prevent the input event which updates state. */
static void wait_playing(vlc_playlist_t *playlist, input_item_t *item)
{
    vlc_player_t *player = vlc_playlist_GetPlayer(playlist);
    const vlc_tick_t deadline = vlc_tick_now() + VLC_TICK_FROM_SEC(5);
    while (vlc_player_GetState(player) != VLC_PLAYER_STATE_PLAYING
        || vlc_player_GetCurrentMedia(player) != item)
    {
        assert(vlc_tick_now() < deadline);
        vlc_playlist_Unlock(playlist);
        (vlc_tick_sleep)(VLC_TICK_FROM_MS(10));
        vlc_playlist_Lock(playlist);
    }
}

static void check(libvlc_int_t *vlc, input_item_t *items[], bool enqueue)
{
    vlc_playlist_t *playlist = vlc_playlist_New(VLC_OBJECT(vlc),
                                      VLC_PLAYLIST_PREPARSING_DISABLED, 1, 0);
    assert(playlist);
    vlc_playlist_Lock(playlist);
    assert(vlc_playlist_Append(playlist, items, 1) == VLC_SUCCESS);
    assert(vlc_playlist_PlayAt(playlist, 0) == VLC_SUCCESS);
    wait_playing(playlist, items[0]);
    /* Playing from the interface does not count */
    assert(vlc_playlist_GetExternalPlayGeneration(playlist) == 0);

    assert(terrikon_IpcAppend(playlist, items + 1, 2, enqueue));
    assert(vlc_playlist_GetExternalPlayGeneration(playlist) == !enqueue);
    assert(vlc_playlist_Count(playlist) == 3);
    for (size_t i = 0; i < 3; ++i)
        assert(vlc_playlist_item_GetMedia(vlc_playlist_Get(playlist, i))
               == items[i]);
    assert(vlc_playlist_GetCurrentIndex(playlist) == (enqueue ? 0 : 1));
    wait_playing(playlist, items[enqueue ? 0 : 1]);
    vlc_playlist_Stop(playlist);
    vlc_playlist_Unlock(playlist);
    vlc_playlist_Delete(playlist);
}

int main(int argc, char *argv[])
{
    assert(argc == 4);
    libvlc_int_t *vlc = libvlc_InternalCreate();
    assert(vlc);
    const char *options[] = { "--ignore-config", "--no-media-library",
                              "--aout=adummy", "--no-plugins-cache" };
    assert(libvlc_InternalInit(vlc, 4, options) == VLC_SUCCESS);
    input_item_t *items[3];
    for (int i = 0; i < 3; ++i)
    {
        char *uri = vlc_path2uri(argv[i + 1], NULL);
        assert(uri);
        items[i] = input_item_New(uri, NULL);
        free(uri);
        assert(items[i]);
    }
    check(vlc, items, true);
    check(vlc, items, false);
    for (int i = 0; i < 3; ++i)
        input_item_Release(items[i]);
    libvlc_InternalCleanup(vlc);
    libvlc_InternalDestroy(vlc);
    return 0;
}
