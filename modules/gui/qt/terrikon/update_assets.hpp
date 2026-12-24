/*****************************************************************************
 * update_assets.hpp: identify the Windows installer for a Terrikon release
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
#ifndef TERRIKON_UPDATE_ASSETS_HPP
#define TERRIKON_UPDATE_ASSETS_HPP

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

namespace terrikon {

inline const char releaseRoot[] = "https://github.com/LeonovAndreww/Terrikon/releases";
/* More than three times the v4.0.0-terrikon.5 installer. A missing or
 * invalid size cannot start an unbounded executable download. */
constexpr qint64 maxInstallerBytes = 256 * 1024 * 1024;

/* The architecture of this build, as in the names of the installers.
 * Empty if there is none for it. */
#if defined(Q_PROCESSOR_ARM_64)
inline const char windowsArch[] = "winarm64";
#elif defined(Q_PROCESSOR_X86_64)
inline const char windowsArch[] = "win64";
#else
inline const char windowsArch[] = "";
#endif

enum class WindowsPackageVariant { Unknown, Normal, Legacy };

inline WindowsPackageVariant windowsPackageVariant(const QString &name)
{
    if (name == QLatin1String("normal"))
        return WindowsPackageVariant::Normal;
    if (name == QLatin1String("legacy"))
        return WindowsPackageVariant::Legacy;
    return WindowsPackageVariant::Unknown;
}

inline WindowsPackageVariant windowsUpdateVariant(WindowsPackageVariant build,
                                                  WindowsPackageVariant installed,
                                                  int windowsMajor, int windowsMinor)
{
    if (installed != build)
        return WindowsPackageVariant::Unknown;
    if (windowsMajor >= 10)
        return installed;
    if (windowsMajor == 6 && windowsMinor >= 1 && windowsMinor <= 3
        && installed == WindowsPackageVariant::Legacy)
        return installed;
    return WindowsPackageVariant::Unknown;
}

struct WindowsUpdateAssets
{
    QString setupName, setupUrl, checksumUrl;
    qint64 size = 0;
};

inline WindowsUpdateAssets windowsUpdateAssets(const QJsonObject &release, const QString &tag,
                                               WindowsPackageVariant variant,
                                               const QString &arch = QString::fromLatin1(windowsArch))
{
    if (variant == WindowsPackageVariant::Unknown || arch.isEmpty())
        return {};
    const auto profile = variant == WindowsPackageVariant::Legacy
                       ? QLatin1String("legacy") : QLatin1String("normal");
    const QString assetRoot = QString::fromLatin1(releaseRoot) + QStringLiteral("/download/") + tag
                            + QLatin1Char('/');
    const QString setupName = QStringLiteral("Terrikon-%1-%2-%3-setup.exe")
                                  .arg(tag.mid(1), arch, profile);
    const QString checksumName = QStringLiteral("SHA256SUMS.txt");
    int setups = 0, checksums = 0;
    qint64 size = 0;
    for (const QJsonValue &v : release.value(QStringLiteral("assets")).toArray())
    {
        const QJsonObject asset = v.toObject();
        const QString name = asset.value(QStringLiteral("name")).toString();
        const QString link = asset.value(QStringLiteral("browser_download_url")).toString();
        if (name == setupName && link == assetRoot + setupName)
        {
            ++setups;
            size = asset.value(QStringLiteral("size")).toInteger();
        }
        else if (name == checksumName && link == assetRoot + checksumName)
            ++checksums;
    }
    if (setups != 1 || checksums != 1 || size <= 0 || size > maxInstallerBytes)
        return {};
    return { setupName, assetRoot + setupName, assetRoot + checksumName, size };
}

}
#endif
