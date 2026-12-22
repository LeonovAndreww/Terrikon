// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef TERRIKON_LIBRARY_APPEND_HPP
#define TERRIKON_LIBRARY_APPEND_HPP

#include <vlc_common.h>
#include <vlc_threads.h>
#include <vlc_playlist.h>
#include <vlc_cxx_helpers.hpp>

namespace terrikon {

/// An explicit queue insertion must not add the file's siblings.
class LibraryAppend
{
public:
    explicit LibraryAppend(vlc_playlist_t *playlist, bool enabled = true)
        : m_playlist(enabled ? playlist : nullptr),
          m_owner(m_playlist ? vlc_thread_id() : 0)
    {
        if (!m_playlist)
            return;
        vlc::threads::mutex_locker lock(s_lock);
        m_next = s_active;
        s_active = this;
    }

    ~LibraryAppend()
    {
        if (!m_playlist)
            return;
        vlc::threads::mutex_locker lock(s_lock);
        // Other playlists and threads can enter or leave in any order.
        auto **link = &s_active;
        while (*link != this)
        {
            assert(*link);
            link = &(*link)->m_next;
        }
        *link = m_next;
    }

    LibraryAppend(const LibraryAppend &) = delete;
    LibraryAppend &operator=(const LibraryAppend &) = delete;

    static bool active(vlc_playlist_t *playlist)
    {
        vlc::threads::mutex_locker lock(s_lock);
        if (!s_active)
            return false;
        // On Windows vlc_thread_id() calls GetCurrentThreadId(), without
        // introducing per-thread state into the Qt plugin.
        const auto owner = vlc_thread_id();
        for (const auto *entry = s_active; entry; entry = entry->m_next)
            if (entry->m_playlist == playlist && entry->m_owner == owner)
                return true;
        return false;
    }

private:
    vlc_playlist_t *const m_playlist;
    const unsigned long m_owner;
    LibraryAppend *m_next = nullptr;

    // Only list operations take this lock; no queue operations or callbacks
    // execute while it is held. Stack nodes are removed before destruction.
    inline static vlc::threads::mutex s_lock;
    inline static LibraryAppend *s_active = nullptr;
};

} // namespace terrikon

#endif
