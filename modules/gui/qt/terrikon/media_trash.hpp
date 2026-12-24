/*****************************************************************************
 * media_trash.hpp: move only the confirmed media file to the system trash
 *****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *****************************************************************************/

#ifndef TERRIKON_MEDIA_TRASH_HPP
#define TERRIKON_MEDIA_TRASH_HPP

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUrl>

namespace terrikon {

enum class MediaTrashResult { Changed, Failed, Moved };

inline QString trashableMediaPath(const QString &mrl)
{
    const QUrl url(mrl, QUrl::StrictMode);
    if (!url.isValid() || !url.isLocalFile() || url.hasQuery() || url.hasFragment())
        return {};
    const QString path = url.toLocalFile();
    return QDir::isAbsolutePath(path) ? path : QString{};
}

inline MediaTrashResult moveConfirmedMediaToTrash(const QString &confirmedMrl,
                                                   const QString &currentMrl)
{
    const QString path = trashableMediaPath(confirmedMrl);
    if (path.isEmpty() || currentMrl != confirmedMrl || !QFileInfo(path).isFile())
        return MediaTrashResult::Changed;

    QFile file(path);
    // A trash service may be unavailable, e.g. on network drives. Never
    // fall back to QFile::remove() or any permanent deletion.
    return file.moveToTrash() ? MediaTrashResult::Moved : MediaTrashResult::Failed;
}

}

#endif
