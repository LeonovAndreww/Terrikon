/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef VLC_TERRIKON_IPC_PLAYLIST_H
#define VLC_TERRIKON_IPC_PLAYLIST_H

#include <vlc_common.h>
#include <vlc_playlist.h>

/* Called with the playlist lock held. Report a successful append even
 * when starting playback fails, so the sender does not open a duplicate. */
static inline bool
terrikon_IpcAppend(vlc_playlist_t *playlist, input_item_t *const items[],
                   size_t count, bool enqueue)
{
    const size_t first = vlc_playlist_Count(playlist);
    if (vlc_playlist_Append(playlist, items, count) != VLC_SUCCESS)
        return false;
    if (!enqueue)
        vlc_playlist_PlayAtExternal(playlist, first);
    return true;
}

#endif
