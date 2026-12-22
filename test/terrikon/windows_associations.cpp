/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "dialogs/preferences/windows_associations.hpp"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <cassert>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    using namespace terrikon::associations;
    const QTemporaryDir dir;
    assert(dir.isValid());
    const QDir base(dir.path());
    assert(base.mkdir(QStringLiteral("installed")) && base.mkdir(QStringLiteral("portable")));
    const QString registered = base.filePath(QStringLiteral("installed/terrikon.exe"));
    const QString portable = base.filePath(QStringLiteral("portable/terrikon.exe"));
    for (const QString &path : {registered, portable})
    {
        QFile file(path);
        assert(file.open(QIODevice::WriteOnly));
    }

    assert(registeredName() == QStringLiteral("Terrikon"));
    assert(registeredCopy(capabilityPath(), registered, registered));
    assert(registeredCopy(capabilityPath().toLower(), registered,
                          base.filePath(QStringLiteral("installed/../installed/terrikon.exe"))));
    assert(!registeredCopy(capabilityPath(), registered, portable));
    assert(!registeredCopy(capabilityPath(), {}, portable));
    assert(!registeredCopy({}, registered, registered));
    assert(!registeredCopy(QStringLiteral("Software\\Clients\\Media\\VLC\\Capabilities"),
                           registered, registered));
    assert(!registeredCopy(capabilityPath(), registered + QStringLiteral(".old"), registered));
    assert(defaultAppsUrl(false).toEncoded() == "ms-settings:defaultapps");
    assert(defaultAppsUrl(true).toEncoded() == "ms-settings:defaultapps?registeredAppMachine=Terrikon");
}
