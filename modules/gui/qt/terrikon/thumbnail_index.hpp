/*****************************************************************************
 * thumbnail_index.hpp: validate complete seek-preview cache entries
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

#ifndef TERRIKON_THUMBNAIL_INDEX_HPP
#define TERRIKON_THUMBNAIL_INDEX_HPP

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QVector>
#include <cmath>

namespace terrikon {

inline constexpr int thumbnailIndexLimit = 16384;

inline bool thumbnailSheetExists(const QDir &dir, int sheet)
{
    const QFileInfo image(dir.filePath(QStringLiteral("sheet-%1.jpg").arg(sheet, 3, 10, QLatin1Char('0'))));
    return image.isFile() && !image.isSymLink() && image.size() > 0;
}

inline QVector<double> readThumbnailIndex(const QString &path, int cells)
{
    if (cells <= 0 || QFileInfo(path).isSymLink())
        return {};
    const QDir dir(path);
    const QFileInfo info(dir.filePath(QStringLiteral("index.txt")));
    QFile file(info.filePath());
    if (info.isSymLink() || !file.open(QIODevice::ReadOnly | QIODevice::Text)
            || file.size() > thumbnailIndexLimit * 64)
        return {};
    QVector<double> result;
    while (!file.atEnd())
    {
        bool ok = false;
        const QByteArray line = file.readLine(65);
        const double time = line.trimmed().toDouble(&ok);
        if (!ok || !std::isfinite(time) || !line.endsWith('\n') || result.size() >= thumbnailIndexLimit
                || (!result.isEmpty() && time < result.back()))
            return {};
        result.push_back(time);
    }
    if (result.isEmpty() || !thumbnailSheetExists(dir, 1)
            || !thumbnailSheetExists(dir, int((result.size() + cells - 1) / cells)))
        return {};
    return result;
}

inline bool writeThumbnailIndex(const QString &path, const QVector<double> &times, int cells)
{
    const QDir dir(path);
    if (cells <= 0 || times.isEmpty() || times.size() > thumbnailIndexLimit)
        return false;
    for (int sheet = 1; sheet <= (times.size() + cells - 1) / cells; ++sheet)
        if (!thumbnailSheetExists(dir, sheet))
            return false;
    QByteArray body;
    double previous = times.front();
    for (double time : times)
    {
        if (!std::isfinite(time) || time < previous)
            return false;
        body.append(QByteArray::number(time, 'g', 17) + '\n');
        previous = time;
    }
    QSaveFile index(dir.filePath(QStringLiteral("index.txt")));
    return index.open(QIODevice::WriteOnly | QIODevice::Text)
        && index.write(body) == body.size() && index.commit();
}

}
#endif
