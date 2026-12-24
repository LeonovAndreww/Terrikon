/*****************************************************************************
 * Copyright (C) 2026 Terrikon contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *****************************************************************************/

#ifndef TERRIKON_AUTOPLAY_POLICY_HPP
#define TERRIKON_AUTOPLAY_POLICY_HPP

#include <vlc_playlist.h>
#include <vlc_player.h>

namespace terrikon
{

// The caller holds the playlist/player lock.
inline void applyAutoplayPolicy(vlc_playlist_t *playlist, bool enabled, bool requestedPause,
                                bool policyEnabled = true)
{
    const bool repeatCurrent = vlc_playlist_GetPlaybackRepeat(playlist) == VLC_PLAYLIST_PLAYBACK_REPEAT_CURRENT
                            && vlc_playlist_GetCurrentIndex(playlist) != -1;
    const bool goOn = enabled && (repeatCurrent || vlc_playlist_HasNext(playlist));
    const bool allowHold = vlc_playlist_GetMediaStoppedAction(playlist) == VLC_PLAYLIST_MEDIA_STOPPED_CONTINUE;
    vlc_player_SetPlayAndPause(vlc_playlist_GetPlayer(playlist), allowHold && (requestedPause || (policyEnabled && !goOn)));
}

}

#endif
