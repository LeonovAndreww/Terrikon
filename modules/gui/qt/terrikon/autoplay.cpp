/*****************************************************************************
 * autoplay.cpp: what happens when a video ends
 *****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/
#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "autoplay.hpp"
#include "playlist/playlist_controller.hpp"

#include <QSettings>

#include <vlc_player.h>

namespace terrikon {

static const char settingsKey[] = "Terrikon/autoplay";

Autoplay::Autoplay(qt_intf_t *intf, QObject *parent)
    : QObject(parent)
    , m_intf(intf)
{
    m_enabled = m_intf->mainSettings->value(QString::fromLatin1(settingsKey), true).toBool();

    using vlc::playlist::PlaylistController;
    auto *playlist = m_intf->p_mainPlaylistController;
    connect(playlist, &PlaylistController::hasNextChanged, this, &Autoplay::apply);
    connect(playlist, &PlaylistController::repeatModeChanged, this, &Autoplay::apply);
    connect(playlist, &PlaylistController::currentIndexChanged, this, &Autoplay::apply);
    apply();
}

void Autoplay::setEnabled(bool enabled)
{
    if (m_enabled == enabled)
        return;
    m_enabled = enabled;
    m_intf->mainSettings->setValue(QString::fromLatin1(settingsKey), enabled);
    apply();
    emit enabledChanged();
}

void Autoplay::apply()
{
    auto *playlist = m_intf->p_mainPlaylistController->getPlaylist().m_playlist;
    vlc::playlist::vlc_playlist_locker lock{ playlist };

    /* Manual Next can be unavailable even though Repeat One will replay the
     * current entry at EOF. Do not pause the player before it can do so. */
    const bool repeatCurrent = vlc_playlist_GetPlaybackRepeat(playlist) == VLC_PLAYLIST_PLAYBACK_REPEAT_CURRENT
                            && vlc_playlist_GetCurrentIndex(playlist) != -1;
    const bool goOn = m_enabled && (repeatCurrent || vlc_playlist_HasNext(playlist));
    vlc_player_SetPlayAndPause(vlc_playlist_GetPlayer(playlist), !goOn);
}

}
