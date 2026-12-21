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

#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QTemporaryFile>

namespace recovery {

inline QString previousSnapshot(const QString &path)
{
    return path + QStringLiteral(".old");
}

inline bool openSnapshot(QFile &file)
{
    if (!QFileInfo(file).isFile() || !file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray header = file.readLine(16);
    return header.trimmed() == QByteArrayLiteral("#EXTM3U") && !file.atEnd()
        && file.seek(file.size() - 1) && file.read(1) == QByteArrayLiteral("\n")
        && file.seek(0);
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
