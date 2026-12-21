/*****************************************************************************
 * Copyright (C) 2026 Terrikon contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *****************************************************************************/

#ifndef RECENT_VIDEO_CACHE_HPP
#define RECENT_VIDEO_CACHE_HPP

#include <QDir>
#include <QStringList>
#include <QUrl>

namespace terrikon
{

inline bool isEphemeralVideo(const QUrl &url, const QStringList &roots)
{
    if (roots.isEmpty() || !url.isValid() || !url.isLocalFile())
        return false;
    const QString local = QDir::fromNativeSeparators(url.toLocalFile());
    if (!QDir::isAbsolutePath(local))
        return false;
    const QString path = QDir::cleanPath(local);
    for (const QString &root : roots)
    {
        // Root paths are obtained from Windows. Match descendants, not
        // substring lookalikes, and never treat a whole drive as temporary.
        if (root.isEmpty() || !QDir::isAbsolutePath(root))
            continue;
        QString prefix = QDir::cleanPath(QDir::fromNativeSeparators(root));
        if (prefix.endsWith(u'/') || QDir(prefix).isRoot())
            continue;
        const qsizetype len = prefix.size();
        prefix += u'/';
        if (path.size() > len + 1 && path.startsWith(prefix, Qt::CaseInsensitive))
            return true;
    }
    return false;
}

}

#endif
