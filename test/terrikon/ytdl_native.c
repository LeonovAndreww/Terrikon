/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <vlc_common.h>
#include <vlc_playlist.h>
#include <vlc_player.h>
#include <vlc_input_item.h>
#include <vlc_threads.h>
#include <stdatomic.h>
#include <assert.h>

libvlc_int_t *libvlc_InternalCreate(void);
int libvlc_InternalInit(libvlc_int_t *, int, const char *[]);
void libvlc_InternalCleanup(libvlc_int_t *);
void libvlc_InternalDestroy(libvlc_int_t *);

struct observations {
    atomic_int children, stopped, eos;
    vlc_sem_t changed;
};

static void subitems(vlc_player_t *player, input_item_t *item,
                     const input_item_node_t *node, void *opaque)
{
    (void) player; (void) item;
    struct observations *o = opaque;
    atomic_store(&o->children, node->i_children);
    vlc_sem_post(&o->changed);
}

static void stopping(vlc_player_t *player, input_item_t *item,
                     enum vlc_player_media_stopping_reason reason, void *opaque)
{
    (void) player; (void) item;
    struct observations *o = opaque;
    if (reason == VLC_PLAYER_MEDIA_STOPPING_EOS)
        atomic_fetch_add(&o->eos, 1);
    atomic_fetch_add(&o->stopped, 1);
    vlc_sem_post(&o->changed);
}

int main(int argc, char **argv)
{
    assert(argc == 4);
    libvlc_int_t *vlc = libvlc_InternalCreate();
    assert(vlc);
    char *tool;
    assert(asprintf(&tool, "--ytdl-path=%s", argv[2]) >= 0);
    const char *opts[] = { "--ignore-config", "--no-media-library", "--aout=adummy",
        "--no-video", "--no-metadata-network-access", "--preferred-resolution=1080",
        "--verbose=0", tool };
    assert(libvlc_InternalInit(vlc, ARRAY_SIZE(opts), opts) == VLC_SUCCESS);
    free(tool);
    vlc_playlist_t *list = vlc_playlist_New(VLC_OBJECT(vlc),
                    VLC_PLAYLIST_PREPARSING_DISABLED, 1, 0);
    assert(list);
    struct observations o = {0};
    vlc_sem_init(&o.changed, 0);
    const struct vlc_player_cbs callbacks = {
        .on_media_subitems_changed = subitems,
        .on_stopping_current_media = stopping,
    };
    char *mrl;
    assert(asprintf(&mrl, "ytdl://%s", argv[1]) >= 0);
    input_item_t *item = input_item_New(mrl, NULL);
    free(mrl);
    assert(item);
    const bool playlist = !strcmp(argv[3], "playlist");
    const bool cancel = !strcmp(argv[3], "cancel");
    const bool timeout = !strcmp(argv[3], "timeout");
    vlc_playlist_Lock(list);
    vlc_player_t *player = vlc_playlist_GetPlayer(list);
    vlc_player_listener_id *listener = vlc_player_AddListener(player, &callbacks, &o);
    assert(listener);
    vlc_playlist_SetMediaStoppedAction(list, playlist
        ? VLC_PLAYLIST_MEDIA_STOPPED_CONTINUE : VLC_PLAYLIST_MEDIA_STOPPED_STOP);
    assert(vlc_playlist_AppendOne(list, item) == VLC_SUCCESS);
    vlc_tick_t start = vlc_tick_now();
    assert(vlc_playlist_PlayAt(list, 0) == VLC_SUCCESS);
    vlc_playlist_Unlock(list);
    if (cancel) {
        assert(vlc_sem_timedwait(&o.changed, start + VLC_TICK_FROM_MS(300)) != 0);
        vlc_playlist_Lock(list);
        vlc_playlist_Stop(list);
        vlc_playlist_Unlock(list);
    }
    const int expected = playlist ? 2 : 1;
    const vlc_tick_t deadline = start + VLC_TICK_FROM_SEC(timeout ? 34 : cancel ? 3 : 15);
    while ((playlist ? atomic_load(&o.eos) : atomic_load(&o.stopped)) < expected
            && vlc_tick_now() < deadline)
        if (vlc_sem_timedwait(&o.changed, deadline) != 0)
            break;
    if (playlist)
        assert(atomic_load(&o.children) == 2 && atomic_load(&o.eos) == 2);
    else {
        assert(atomic_load(&o.stopped) == 1);
        assert(atomic_load(&o.eos) == (cancel || timeout ? 0 : 1));
    }
    if (timeout)
        assert(vlc_tick_now() - start >= VLC_TICK_FROM_SEC(29));
    vlc_playlist_Lock(list);
    vlc_playlist_Stop(list);
    vlc_player_RemoveListener(player, listener);
    vlc_playlist_Unlock(list);
    vlc_playlist_Delete(list);
    input_item_Release(item);
    libvlc_InternalCleanup(vlc);
    libvlc_InternalDestroy(vlc);
}
