/*****************************************************************************
 * clipboard_clips.hpp: retention of published clipboard clips
 *****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *****************************************************************************/
#ifndef TERRIKON_CLIPBOARD_CLIPS_HPP
#define TERRIKON_CLIPBOARD_CLIPS_HPP
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QUrl>
#include <memory>

namespace terrikon {
// Keep the cache with the active installed or portable Terrikon profile.
QString clipboardClipRoot();

inline bool ordinaryClipDirectory(const QFileInfo &info)
{
    return info.isDir() && !info.isSymLink() && !info.isJunction();
}

inline std::shared_ptr<QTemporaryDir> createClipboardClipDirectory(const QString &root)
{
    if (root.isEmpty() || !QDir().mkpath(root) || !ordinaryClipDirectory(QFileInfo(root)))
        return {};
    auto dir = std::make_shared<QTemporaryDir>(QDir(root).filePath(QStringLiteral("copy-XXXXXX")));
    return dir->isValid() ? dir : nullptr;
}

inline const QString clipboardClipMarker = QStringLiteral(".terrikon-copy-v1");

inline bool stampClipboardClip(QTemporaryDir &dir, const QString &path)
{
    // A published path can be in another application's possession. Keep
    // it even if recording retention metadata fails.
    dir.setAutoRemove(false);
    const QFileInfo info(path);
    if (!info.isFile() || info.isSymLink() || info.absolutePath() != dir.path())
        return false;
    const QJsonObject record{
        {QStringLiteral("file"), info.fileName()},
        {QStringLiteral("size"), QString::number(info.size())},
        {QStringLiteral("modified"), QString::number(info.lastModified().toMSecsSinceEpoch())}
    };
    QSaveFile marker(dir.filePath(clipboardClipMarker));
    const QByteArray bytes = QJsonDocument(record).toJson(QJsonDocument::Compact);
    return marker.open(QIODevice::WriteOnly) && marker.write(bytes) == bytes.size() && marker.commit();
}

inline QString clipboardClipPath(const QString &path)
{
    QString clean = QDir::cleanPath(QDir::fromNativeSeparators(path));
#ifdef _WIN32
    clean = clean.toCaseFolded();
#endif
    return clean;
}

// Only previously published, tagged clipboard copies qualify. Never remove
// a user-selected destination, recovery folder, or unfamiliar directory.
inline int pruneClipboardClips(const QString &root, const QList<QUrl> &protectedUrls,
                               QDateTime now = QDateTime::currentDateTimeUtc())
{
    if (root.isEmpty() || !ordinaryClipDirectory(QFileInfo(root)))
        return 0;
    QStringList protectedPaths;
    for (const QUrl &url : protectedUrls)
        if (url.isLocalFile())
            protectedPaths.append(clipboardClipPath(url.toLocalFile()));
    // URLs do not tell us when another application finished receiving them.
    // Keep current clipboard files and allow a generous grace period.
    const QDateTime cutoff = now.addDays(-7);
    QDirIterator dirs(root, {QStringLiteral("copy-*")}, QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
    int examined = 0, removed = 0;
    while (examined < 256 && removed < 32 && dirs.hasNext())
    {
        const QString path = dirs.next();
        ++examined;
        if (!ordinaryClipDirectory(QFileInfo(path)))
            continue;
        const QDir dir(path);
        const QFileInfo markerInfo(dir.filePath(clipboardClipMarker));
        if (!markerInfo.isFile() || markerInfo.isSymLink() || markerInfo.size() > 4096
            || markerInfo.lastModified() >= cutoff)
            continue;
        QFile marker(markerInfo.absoluteFilePath());
        if (!marker.open(QIODevice::ReadOnly))
            continue;
        const auto record = QJsonDocument::fromJson(marker.read(4097)).object();
        marker.close();
        const QString name = record.value(QStringLiteral("file")).toString();
        if (name.isEmpty() || name == clipboardClipMarker || name == QStringLiteral(".") || name == QStringLiteral("..")
            || name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\')))
            continue;
        const QFileInfo clip(dir.filePath(name));
        if (!clip.isFile() || clip.isSymLink() || clip.isJunction()
            || clip.lastModified() >= cutoff
            || record.value(QStringLiteral("size")).toString() != QString::number(clip.size())
            || record.value(QStringLiteral("modified")).toString() != QString::number(clip.lastModified().toMSecsSinceEpoch()))
            continue;
        if (protectedPaths.contains(clipboardClipPath(clip.absoluteFilePath())))
        {
            // If a very old copy is still on the clipboard, renew its grace
            // period so replacing the clipboard does not immediately prune it.
            if (marker.open(QIODevice::ReadWrite))
                marker.setFileTime(now, QFileDevice::FileModificationTime);
            continue;
        }
        QDirIterator entries(path, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
        int count = 0;
        while (count < 3 && entries.hasNext())
        {
            entries.next();
            ++count;
        }
        if (count != 2)
            continue;
        if (!QFile::remove(clip.absoluteFilePath()))
            continue;
        QFile::remove(markerInfo.absoluteFilePath());
        QDir(root).rmdir(dir.dirName());
        ++removed;
    }
    return removed;
}
}
#endif
