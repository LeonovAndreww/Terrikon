/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_WINDOWS_ASSOCIATIONS_HPP
#define TERRIKON_WINDOWS_ASSOCIATIONS_HPP

#include <QFileInfo>
#include <QUrl>

namespace terrikon::associations {

// These are the machine registration written by the Terrikon NSIS setup.
// Do not borrow registrations from VLC, or from another installed copy.
inline QString registeredName() { return QStringLiteral("Terrikon"); }
inline QString capabilityPath()
{
    return QStringLiteral("Software\\Clients\\Media\\Terrikon\\Capabilities");
}

inline bool registeredCopy(const QString &registeredCapabilities, const QString &registeredExecutable,
                           const QString &runningExecutable)
{
    if (registeredCapabilities.compare(capabilityPath(), Qt::CaseInsensitive) != 0
         || registeredExecutable.isEmpty() || runningExecutable.isEmpty())
        return false;
    const auto actual = QFileInfo(runningExecutable).canonicalFilePath();
    const auto expected = QFileInfo(registeredExecutable).canonicalFilePath();
    return !actual.isEmpty() && actual.compare(expected, Qt::CaseInsensitive) == 0;
}

inline QUrl defaultAppsUrl(bool supportsAppPage)
{
    return QUrl(supportsAppPage
        ? QStringLiteral("ms-settings:defaultapps?registeredAppMachine=") + registeredName()
        : QStringLiteral("ms-settings:defaultapps"));
}

}
#endif
