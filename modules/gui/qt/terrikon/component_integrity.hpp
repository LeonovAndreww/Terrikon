/*****************************************************************************
 * component_integrity.hpp: check component downloads before use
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
#ifndef TERRIKON_COMPONENT_INTEGRITY_HPP
#define TERRIKON_COMPONENT_INTEGRITY_HPP

#include <QCryptographicHash>
#include <QFile>
#include <QRegularExpression>

#include <atomic>

namespace terrikon {

inline QByteArray componentChecksum(const QByteArray &sums, const QByteArray &asset, bool bare)
{
    const auto valid = [](const QByteArray &hash) {
        static const QRegularExpression hex(QStringLiteral("^[0-9a-fA-F]{64}$"));
        return hex.match(QString::fromLatin1(hash)).hasMatch();
    };
    if (bare)
    {
        const QByteArray value = sums.trimmed();
        return valid(value) ? value.toLower() : QByteArray();
    }
    QByteArray found;
    for (const auto &raw : sums.split('\n'))
    {
        const auto line = raw.trimmed();
        if (line.size() <= 65 || line.at(64) != ' ')
            continue;
        auto name = line.mid(65).trimmed();
        if (name.startsWith('*'))
            name.remove(0, 1);
        if (name != asset)
            continue;
        const auto hash = line.left(64);
        if (!found.isEmpty() || !valid(hash))
            return {};
        found = hash.toLower();
    }
    return found;
}

inline bool matchesComponentChecksum(const QString &download, const QString &checksum,
                                     const QByteArray &asset, bool bare,
                                     const std::atomic_bool *cancelled = nullptr)
{
    QFile sums(checksum), package(download);
    if (!sums.open(QIODevice::ReadOnly) || sums.size() > 65536)
        return false;
    const auto expected = componentChecksum(sums.readAll(), asset, bare);
    if (expected.isEmpty() || !package.open(QIODevice::ReadOnly)
            || package.size() <= 0 || package.size() > 256 * 1024 * 1024)
        return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    qint64 left = package.size();
    while (left > 0)
    {
        if (cancelled && cancelled->load(std::memory_order_relaxed))
            return false;
        const auto block = package.read(qMin(left, qint64(128 * 1024)));
        if (block.isEmpty())
            return false;
        hash.addData(block);
        left -= block.size();
    }
    return package.atEnd() && hash.result().toHex() == expected;
}

}
#endif
