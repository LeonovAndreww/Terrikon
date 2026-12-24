/*****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * ( at your option ) any later version.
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
#ifndef TERRIKON_FOLDER_TREE_HPP
#define TERRIKON_FOLDER_TREE_HPP

#include <QMutex>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QDir>
#include <QUrl>

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <utility>

#include <vlc_media_library.h>

class QMenu;

namespace terrikon {

inline constexpr auto localPathCaseSensitivity =
#ifdef _WIN32
    Qt::CaseInsensitive;
#else
    Qt::CaseSensitive;
#endif

inline QString localPathIdentity(const QString &path)
{
    if (path.isEmpty())
        return {};
    auto clean = QDir::cleanPath(QDir::fromNativeSeparators(path));
    if (localPathCaseSensitivity == Qt::CaseInsensitive)
        clean = clean.toLower();
    return clean;
}

/* Compare local paths, not the spelling of their escapes. For network
 * URLs keep the path case and encoded separators (e.g. smb A%2FB != A/B). */
inline QUrl mediaPathIdentity(QUrl url)
{
    if (!url.isLocalFile())
        return url.adjusted(QUrl::NormalizePathSegments);
    if (url.host().isEmpty())
        return QUrl::fromLocalFile(localPathIdentity(url.toLocalFile()));
    url.setPath(localPathIdentity(url.path(QUrl::FullyDecoded)), QUrl::DecodedMode);
    return url;
}

inline QString folderIdentity(const QUrl &mrl)
{
    auto url = mediaPathIdentity(mrl);
    if (url.isEmpty() || !url.isValid())
        return {};
    auto path = url.path(QUrl::FullyEncoded);
    if (!path.endsWith(QLatin1Char('/')))
    {
        path += QLatin1Char('/');
        url.setPath(path, QUrl::StrictMode);
    }
    return url.toString(QUrl::FullyEncoded);
}

inline QString parentFolderIdentity(const QUrl &mrl)
{
    auto url = mediaPathIdentity(mrl);
    auto path = url.path(QUrl::FullyEncoded);
    if (path.endsWith(QLatin1Char('/')))
        path.chop(1);
    const auto slash = path.lastIndexOf(QLatin1Char('/'));
    if (slash < 0)
        return {};
    if (url.isLocalFile() && slash == 0
        && (!url.host().isEmpty() || (path.size() == 3 && path.endsWith(QLatin1Char(':')))))
        return {}; // a Windows drive or UNC share has no parent
    url.setPath(path.left(slash + 1), QUrl::StrictMode);
    return url.toString(QUrl::FullyEncoded);
}

/* A MediaLib owns one cache; tasks may hold it past a model reset. Do not
 * publish a build that crossed an invalidation. The library calls in the
 * build must run outside the mutex (they can deliver more events). */
template <class Snapshot>
class FolderSnapshotCache
{
public:
    template <class Build>
    std::shared_ptr<const Snapshot> get(const Build &build)
    {
        std::shared_ptr<const Snapshot> next;
        for (int attempt = 0; attempt < 2; ++attempt)
        {
            uint64_t generation;
            {
                std::lock_guard<std::mutex> lock(m_lock);
                if (m_snapshot)
                    return m_snapshot;
                generation = m_generation;
            }
            next = build();
            std::lock_guard<std::mutex> lock(m_lock);
            if (m_snapshot)
                return m_snapshot;
            if (generation == m_generation)
                return m_snapshot = std::move(next);
        }
        // Scans can invalidate faster than we can build. Give this query
        // the last result, but let a subsequent query rebuild the cache.
        return next;
    }

    void invalidate()
    {
        std::lock_guard<std::mutex> lock(m_lock);
        ++m_generation;
        m_snapshot.reset();
    }

private:
    std::mutex m_lock;
    uint64_t m_generation = 0;
    std::shared_ptr<const Snapshot> m_snapshot;
};

struct VideoFolderTree;
class VideoFolderCache : public FolderSnapshotCache<VideoFolderTree> {};

/* Which folders of the media library are shown opened in Videos, in place
 * of the folder itself ("expanded"), by MRL. A folder added to the media
 * library shows as one folder until expanded. Kept in the settings. */
class FolderExpansion : public QObject
{
    Q_OBJECT

public:
    static FolderExpansion *instance();

    /* Safe from any thread: the media library thread reads it */
    QSet<QString> expanded() const;

    void expand(const QString &mrl);
    /* Collapses the folder and every folder under it */
    void collapse(const QString &mrl);

signals:
    void changed();

private:
    FolderExpansion();
    void save() const;

    mutable QMutex m_lock;
    QSet<QString> m_expanded;
};

/* What is written under the covers of Videos, in this order: "duration",
 * "count", "size", "mtime", "last_played". Kept in the settings. */
class VideoFields : public QObject
{
    Q_OBJECT

public:
    static VideoFields *instance();

    QStringList fields() const { return m_fields; }
    void setShown(const QString &field, bool shown);

    static QStringList all();
    /* The fields as checkable entries, for the captions menus */
    static void fillMenu(::QMenu *menu);

signals:
    void changed();

private:
    VideoFields();

    QStringList m_fields;
};

/* A folder MRL with one slash at the end, so that "is under" is a prefix
 * test */
QString folderKey(const char *mrl);

/* Calls fn on the media of a folder, then on those of its subfolders (in
 * the order of their names), down to the bottom, until fn returns false.
 * To be called on the media library thread. */
struct FolderMediaWalk
{
    static constexpr size_t maxFolders = 4096;
    static constexpr size_t maxMedia = 100000;
    QSet<int64_t> folders;
    size_t media = 0;
    std::function<bool()> cancelled;
    bool stopped() const { return cancelled && cancelled(); }
};

// Bounded variant for a user transaction. False means incomplete; do not
// publish a partial selection. Share the walk across selected folders.
bool forEachFolderMedia(vlc_medialibrary_t *ml, int64_t folderId,
                        const std::function<bool(const vlc_ml_media_t &)> &fn,
                        FolderMediaWalk &walk);

void forEachFolderMedia(vlc_medialibrary_t *ml, int64_t folderId,
                        const std::function<bool(const vlc_ml_media_t &)> &fn);

}

#endif
