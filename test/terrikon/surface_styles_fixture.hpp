// SPDX-License-Identifier: GPL-2.0-or-later
// Loads the built-in player styles straight from the source tree.
#ifndef TERRIKON_TEST_SURFACE_STYLES_FIXTURE_HPP
#define TERRIKON_TEST_SURFACE_STYLES_FIXTURE_HPP

#include "../../modules/gui/qt/style/surface_style.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <cassert>

inline QString builtinStyleDir(const QString &repo)
{
    return QDir(repo).filePath(QStringLiteral("modules/gui/qt/style/surfaces"));
}

inline void addBuiltinStyles(SurfaceStyleCatalog &catalog, const QString &repo)
{
    const auto files = QDir(builtinStyleDir(repo)).entryInfoList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
    assert(!files.isEmpty());
    for (const QFileInfo &info : files)
    {
        QFile file(info.absoluteFilePath());
        assert(file.open(QIODevice::ReadOnly));
        catalog.addFile(info.completeBaseName(), file.readAll(), true, info.fileName());
    }
}

// id -> the values PlayerSurfaceTokens.qml reads.
inline QVariantMap builtinStyleValues(const QString &repo)
{
    SurfaceStyleCatalog catalog;
    addBuiltinStyles(catalog, repo);
    catalog.resolve();
    assert(catalog.errors().isEmpty());
    QVariantMap result;
    for (const SurfaceStyle &style : catalog.styles())
        result.insert(style.id, style.toVariant());
    return result;
}

#endif
