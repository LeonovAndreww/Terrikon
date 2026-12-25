/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <vlc_common.h>
#include <vlc_playlist.h>
#include <vlc_player.h>
#include <vlc_input_item.h>
#include <vlc_threads.h>
#include <vlc_url.h>
#include <stdatomic.h>
#include <assert.h>

libvlc_int_t *libvlc_InternalCreate(void);
int libvlc_InternalInit(libvlc_int_t *, int, const char *[]);
void libvlc_InternalCleanup(libvlc_int_t *);
void libvlc_InternalDestroy(libvlc_int_t *);

struct observations {
    atomic_int children, stopped, eos, played;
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

static void state_changed(vlc_player_t *player, enum vlc_player_state state, void *opaque)
{
    (void)player;
    struct observations *o = opaque;
    if (state == VLC_PLAYER_STATE_PLAYING)
        atomic_fetch_add(&o->played, 1);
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
    const bool split = !strcmp(argv[3], "split");
    const bool badAudio = !strcmp(argv[3], "bad-audio");
    const char *opts[] = { "--ignore-config", "--no-media-library", "--aout=adummy",
        split || badAudio ? "--vout=dummy" : "--no-video",
        "--no-metadata-network-access", "--preferred-resolution=1080",
        "--verbose=0", tool };
    assert(libvlc_InternalInit(vlc, ARRAY_SIZE(opts) - !strcmp(argv[2], "default"), opts) == VLC_SUCCESS);
    free(tool);
    vlc_playlist_t *list = vlc_playlist_New(VLC_OBJECT(vlc),
                    VLC_PLAYLIST_PREPARSING_DISABLED, 1, 0);
    assert(list);
    struct observations o = {0};
    vlc_sem_init(&o.changed, 0);
    const struct vlc_player_cbs callbacks = {
        .on_media_subitems_changed = subitems,
        .on_state_changed = state_changed,
        .on_stopping_current_media = stopping,
    };
    char *mrl;
    if (!strcmp(argv[3], "escaped") || split || badAudio) {
        char *encoded = vlc_uri_encode(argv[1]);
        assert(encoded);
        assert(asprintf(&mrl, "ytdl://page/%s", encoded) >= 0);
        free(encoded);
    } else
        assert(asprintf(&mrl, "ytdl://%s", argv[1]) >= 0);
    input_item_t *item = input_item_New(mrl, NULL);
    free(mrl);
    assert(item);
    const bool lazyQueue = !strcmp(argv[3], "lazy-queue");
    const bool playlist = !strcmp(argv[3], "playlist") || lazyQueue;
    const bool next = !strcmp(argv[3], "next");
    const bool cancel = !strcmp(argv[3], "cancel") || next;
    const bool timeout = !strcmp(argv[3], "timeout");
    vlc_playlist_Lock(list);
    vlc_player_t *player = vlc_playlist_GetPlayer(list);
    vlc_player_listener_id *listener = vlc_player_AddListener(player, &callbacks, &o);
    assert(listener);
    vlc_playlist_SetMediaStoppedAction(list, playlist
        ? VLC_PLAYLIST_MEDIA_STOPPED_CONTINUE : VLC_PLAYLIST_MEDIA_STOPPED_STOP);
    if (lazyQueue) {
        const char *paths[] = { "page1.wav", "missing.wav", "page2.wav" };
        for (unsigned i = 0; i < ARRAY_SIZE(paths); ++i) {
            char *url, *uri;
            assert(asprintf(&url, "%s/%s", argv[1], paths[i]) >= 0);
            char *encoded = vlc_uri_encode(url);
            free(url);
            assert(encoded && asprintf(&uri, "ytdl://page/%s", encoded) >= 0);
            free(encoded);
            input_item_t *entry = input_item_New(uri, NULL);
            free(uri);
            assert(entry && vlc_playlist_AppendOne(list, entry) == VLC_SUCCESS);
            input_item_Release(entry);
        }
    } else
        assert(vlc_playlist_AppendOne(list, item) == VLC_SUCCESS);
    if (next) {
        char *uri;
        assert(asprintf(&uri, "%.*s/page1.wav", (int)(strrchr(argv[1], '/') - argv[1]), argv[1]) >= 0);
        input_item_t *entry = input_item_New(uri, NULL);
        free(uri);
        assert(entry && vlc_playlist_AppendOne(list, entry) == VLC_SUCCESS);
        input_item_Release(entry);
    }
    vlc_tick_t start = vlc_tick_now();
    assert(vlc_playlist_PlayAt(list, 0) == VLC_SUCCESS);
    vlc_playlist_Unlock(list);
    if (cancel) {
        assert(vlc_sem_timedwait(&o.changed, start + VLC_TICK_FROM_MS(300)) != 0);
        vlc_playlist_Lock(list);
        if (next)
            assert(vlc_playlist_Next(list) == VLC_SUCCESS);
        else
            vlc_playlist_Stop(list);
        vlc_playlist_Unlock(list);
    }
    if (split) {
        // Observe real selected audio and video in the same player, then seek
        // the primary with its transient companion still selected.
        for (int pass = 0; pass < 2; ++pass) {
            bool selected = false;
            const vlc_tick_t trackDeadline = vlc_tick_now() + VLC_TICK_FROM_SEC(10);
            while (vlc_tick_now() < trackDeadline && !selected) {
                vlc_playlist_Lock(list);
                selected = vlc_player_GetSelectedTrack(player, VIDEO_ES)
                        && vlc_player_GetSelectedTrack(player, AUDIO_ES)
                        && vlc_player_GetTime(player) > VLC_TICK_FROM_MS(100);
                if (selected) {
                    assert(vlc_player_CanSeek(player));
                    vlc_player_SetTime(player, VLC_TICK_FROM_SEC(2));
                }
                vlc_playlist_Unlock(list);
                if (!selected)
                {
                    int result = vlc_sem_timedwait(&o.changed, vlc_tick_now() + VLC_TICK_FROM_MS(20));
                    (void)result;
                }
            }
            assert(selected);
            bool sought = false;
            const vlc_tick_t seekDeadline = vlc_tick_now() + VLC_TICK_FROM_SEC(5);
            while (vlc_tick_now() < seekDeadline && !sought) {
                vlc_playlist_Lock(list);
                sought = vlc_player_GetTime(player) >= VLC_TICK_FROM_MS(1800)
                    && vlc_player_GetSelectedTrack(player, AUDIO_ES)
                    && vlc_player_GetSelectedTrack(player, VIDEO_ES);
                vlc_playlist_Unlock(list);
                if (!sought)
                {
                    int result = vlc_sem_timedwait(&o.changed, vlc_tick_now() + VLC_TICK_FROM_MS(20));
                    (void)result;
                }
            }
            assert(sought);
            const vlc_tick_t endDeadline = vlc_tick_now() + VLC_TICK_FROM_SEC(10);
            while (atomic_load(&o.eos) < pass + 1 && vlc_tick_now() < endDeadline)
                if (vlc_sem_timedwait(&o.changed, endDeadline) != 0)
                    break;
            assert(atomic_load(&o.eos) == pass + 1);
            vlc_mutex_lock(&item->lock);
            assert(item->i_slaves == 0); // no signed URI retained in the item
            vlc_mutex_unlock(&item->lock);
            if (pass == 0) {
                vlc_playlist_Lock(list);
                assert(vlc_playlist_PlayAt(list, 0) == VLC_SUCCESS);
                vlc_playlist_Unlock(list);
            }
        }
    }
    const int expected = playlist || split || next ? 2 : 1;
    const vlc_tick_t deadline = start + VLC_TICK_FROM_SEC(timeout ? 34 : cancel ? 3 : lazyQueue ? 45 : 15);
    while ((playlist ? atomic_load(&o.eos) : atomic_load(&o.stopped)) < expected
            && vlc_tick_now() < deadline)
        if (vlc_sem_timedwait(&o.changed, deadline) != 0)
            break;
    if (split)
        assert(atomic_load(&o.stopped) == 2 && atomic_load(&o.eos) == 2);
    else if (next)
        assert(atomic_load(&o.stopped) == 2 && atomic_load(&o.eos) == 1 && atomic_load(&o.played) == 1);
    else if (lazyQueue)
        assert(atomic_load(&o.stopped) == 3 && atomic_load(&o.eos) == 2);
    else if (playlist)
        assert(atomic_load(&o.children) == 2 && atomic_load(&o.eos) == 2);
    else {
        assert(atomic_load(&o.stopped) == 1);
        assert(atomic_load(&o.eos) == (cancel || timeout || badAudio ? 0 : 1));
    }
    if (badAudio)
        assert(atomic_load(&o.played) == 0);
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
