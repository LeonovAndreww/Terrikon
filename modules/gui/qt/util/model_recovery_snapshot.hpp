/*****************************************************************************
 * Copyright (C) 2024 VLC authors and VideoLAN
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

#ifndef MODEL_RECOVERY_SNAPSHOT_HPP
#define MODEL_RECOVERY_SNAPSHOT_HPP

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTemporaryFile>
#include <QUrl>

namespace recovery {

inline QString previousSnapshot(const QString &path)
{
    return path + QStringLiteral(".old");
}

inline constexpr qint64 maxSnapshotSize = 16 * 1024 * 1024;

inline QUrl mediaUrl(const QString &text)
{
    // A drive letter is not a URI scheme. Normalize native UNC separators
    // before Qt interprets the server name, and leave actual URLs untouched.
    if (text.size() >= 3 && ((text[0] >= u'A' && text[0] <= u'Z')
                          || (text[0] >= u'a' && text[0] <= u'z'))
        && text[1] == u':' && (text[2] == u'/' || text[2] == u'\\'))
    {
        QString path = text;
        return QUrl::fromLocalFile(path.replace(u'\\', u'/'));
    }
    if (text.startsWith(QLatin1String("\\\\")))
    {
        QString path = text;
        return QUrl::fromLocalFile(path.replace(u'\\', u'/'));
    }
    return QUrl(text);
}

// The M3U parser can escape the drive colon. VLC's Windows path encoder
// and the media library's file keys use a literal colon in that position.
inline QByteArray canonicalWindowsDriveMrl(QByteArray mrl)
{
    if (mrl.size() >= 13 && mrl.left(8).compare("file:///", Qt::CaseInsensitive) == 0
        && ((mrl[8] >= 'A' && mrl[8] <= 'Z') || (mrl[8] >= 'a' && mrl[8] <= 'z'))
        && mrl[9] == '%' && mrl[10] == '3' && (mrl[11] == 'A' || mrl[11] == 'a')
        && mrl[12] == '/')
        mrl.replace(9, 3, ":");
    return mrl;
}

inline bool referencesSnapshot(const QUrl &url, const QString &path)
{
    if (!url.isLocalFile())
        return false;
    QUrl localUrl(url);
    if (localUrl.host().compare(QLatin1String("localhost"), Qt::CaseInsensitive) == 0)
        localUrl.setHost(QString());
    const QFileInfo entry(localUrl.toLocalFile());
    const QFileInfo snapshot(path);
#ifdef _WIN32
    constexpr auto sensitivity = Qt::CaseInsensitive;
#else
    constexpr auto sensitivity = Qt::CaseSensitive;
#endif
    const auto same = [&](const QString &lhs, const QString &rhs) {
        return !lhs.isEmpty() && !rhs.isEmpty()
            && QDir::cleanPath(lhs).compare(QDir::cleanPath(rhs), sensitivity) == 0;
    };
    if (same(entry.absoluteFilePath(), snapshot.absoluteFilePath()))
        return true;
    // Do not stat arbitrary media locations, which may be offline SMB
    // shares. Resolve aliases only in the directory containing the snapshot.
    if (!same(entry.absolutePath(), snapshot.absolutePath()))
        return false;
    return same(entry.canonicalFilePath(), snapshot.canonicalFilePath());
}

inline QJsonArray readEntries(const QByteArray &data)
{
    const QJsonObject root = QJsonDocument::fromJson(data).object();
    if (root.value(QStringLiteral("terrikonQueue")).toInt() != 1)
        return {};
    return root.value(QStringLiteral("items")).toArray();
}

inline bool openSnapshot(QFile &file)
{
    if (!QFileInfo(file).isFile() || !file.open(QIODevice::ReadOnly)
        || file.size() > maxSnapshotSize)
        return false;
    const QByteArray header = file.peek(16);
    if (header.startsWith('{'))
        return !readEntries(file.readAll()).isEmpty()
            && file.error() == QFileDevice::NoError && file.seek(0);
    return header.startsWith("#EXTM3U") && file.readLine(16).trimmed() == "#EXTM3U"
        && !file.atEnd() && file.seek(file.size() - 1) && file.read(1) == "\n" && file.seek(0);
}

inline QString snapshotToRestore(const QString &path)
{
    QFile primary(path);
    if (openSnapshot(primary))
        return path;

    // Older builds could stop after moving the saved queue out of the way.
    // The .part file was never committed and must not be offered.
    QFile old(previousSnapshot(path));
    return openSnapshot(old) ? old.fileName() : QString();
}

template <class Serialize>
bool saveSnapshot(const QString &path, const Serialize &serialize)
{
    // The exporter writes by name. Stage beside the final file so paths in
    // the serialized data remain relative to the same directory.
    QTemporaryFile staged(path + QStringLiteral(".part-XXXXXX"));
    if (!staged.open())
        return false;
    const QString stagedPath = staged.fileName();
    staged.close();
    if (!serialize(stagedPath))
        return false;

    QFile input(stagedPath);
    if (!openSnapshot(input))
        return false;
    QSaveFile output(path);
    output.setDirectWriteFallback(false);
    if (!output.open(QIODevice::WriteOnly))
        return false;

    for (;;)
    {
        const QByteArray data = input.read(64 * 1024);
        if (data.isEmpty())
        {
            if (input.error() != QFileDevice::NoError)
                return false;
            break;
        }
        if (output.write(data) != data.size())
            return false;
    }
    if (!output.commit())
        return false;

    QFile::remove(previousSnapshot(path));
    return true;
}

inline void removeSnapshots(const QString &path)
{
    QFile::remove(path);
    QFile::remove(previousSnapshot(path));
}

}

#endif
