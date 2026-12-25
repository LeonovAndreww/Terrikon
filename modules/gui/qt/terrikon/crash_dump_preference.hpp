/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_CRASH_DUMP_PREFERENCE_HPP
#define TERRIKON_CRASH_DUMP_PREFERENCE_HPP

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <optional>

namespace terrikon::crashDumpPreference {

// The launcher reads this marker before libVLC and Qt are loaded.
inline QString path(const QString &profile)
{
    return QDir(profile).filePath(QStringLiteral("crashdump-disabled"));
}

inline std::optional<bool> enabled(const QString &profile)
{
    if (profile.isEmpty() || !QDir::isAbsolutePath(profile))
        return std::nullopt;
    const QFileInfo directory(profile);
    if (!directory.isDir() || !directory.isReadable())
        return std::nullopt;
    const QFileInfo marker(path(profile));
    if (marker.isSymLink())
        return std::nullopt;
    if (!marker.exists())
        return true;
    if (!marker.isFile() || marker.size() != 0)
        return std::nullopt;
    return false;
}

inline bool setEnabled(const QString &profile, bool value)
{
    const auto current = enabled(profile);
    if (!current)
        return false;
    if (*current == value)
        return true;
    if (value)
        return QFile::remove(path(profile));

    QSaveFile marker(path(profile));
    marker.setDirectWriteFallback(false);
    return marker.open(QIODevice::WriteOnly) && marker.commit();
}

}

#endif
