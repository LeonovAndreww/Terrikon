// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef TERRIKON_FOLDER_QUEUE_POLICY_HPP
#define TERRIKON_FOLDER_QUEUE_POLICY_HPP

#include <vlc_playlist.h>
#include "library_append.hpp"

namespace terrikon
{

inline constexpr char folderQueueOption[] = "qt-queue-folder-neighbors";

// Accessed only with the playlist lock held. Re-enabling must not let
// directory scans submitted before an opt-out insert their old results.
class FolderQueuePreference
{
public:
    void setEnabled(bool enabled)
    {
        if (m_enabled != enabled)
        {
            m_enabled = enabled;
            ++m_revision;
        }
    }

    uint64_t revision() const { return m_revision; }
    bool accepts(uint64_t revision) const { return m_enabled && revision == m_revision; }

private:
    bool m_enabled = true;
    uint64_t m_revision = 0;
};

// The caller holds the playlist lock, both before and after enumeration.
inline bool canExpandFolderQueue(vlc_playlist_t *playlist, size_t added)
{
    return added == 1 && vlc_playlist_Count(playlist) == 1
        && vlc_playlist_GetMediaStoppedAction(playlist) == VLC_PLAYLIST_MEDIA_STOPPED_CONTINUE
        && !LibraryAppend::active(playlist);
}

inline bool isFolderQueueSeed(vlc_playlist_t *playlist, uint64_t id)
{
    return canExpandFolderQueue(playlist, 1)
        && vlc_playlist_item_GetId(vlc_playlist_Get(playlist, 0)) == id;
}

}

#endif
