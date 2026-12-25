/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_LINK_FALLBACKS_HPP
#define TERRIKON_LINK_FALLBACKS_HPP

#include "util/shared_input_item.hpp"
#include <vlc_playlist.h>
#include <QHash>
#include <QSet>
#include <QString>
#include <iterator>

namespace vlc::playlist {

// Accessed under the playlist/player lock. Only appended original inputs
// are registered. Keep their identities alive until removal or first failure.
class LinkFallbacks
{
public:
    struct Failure
    {
        SharedInputItem media;
        QString reason;
    };

    void remember(input_item_t *media, const QString &reason)
    {
        if (media && !reason.isEmpty())
            m_entries.insert(media, {SharedInputItem(media), reason});
    }

    Failure take(input_item_t *media) { return m_entries.take(media); }

    void prune(vlc_playlist_t *playlist)
    {
        if (m_entries.isEmpty())
            return;
        QSet<input_item_t *> retained;
        const auto count = vlc_playlist_Count(playlist);
        for (size_t i = 0; i < count; ++i)
        {
            auto *media = vlc_playlist_item_GetMedia(vlc_playlist_Get(playlist, i));
            if (m_entries.contains(media))
                retained.insert(media);
        }
        for (auto it = m_entries.begin(); it != m_entries.end();)
            it = retained.contains(it.key()) ? std::next(it) : m_entries.erase(it);
    }

private:
    QHash<input_item_t *, Failure> m_entries;
};
}
#endif
