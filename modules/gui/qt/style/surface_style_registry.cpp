/*****************************************************************************
 * Copyright (C) 2026 Terrikon authors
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
#include "surface_style_registry.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QJsonDocument>
#include <QSaveFile>

namespace
{
const QString suffix = QStringLiteral(".json");
constexpr qint64 maximumFileSize = 256 * 1024;

bool readFile(const QString &path, QByteArray *data, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        *error = file.errorString();
        return false;
    }
    if (file.size() > maximumFileSize)
    {
        *error = QStringLiteral("the file is too large for a style");
        return false;
    }
    *data = file.readAll();
    return true;
}

bool writeFile(const QString &path, const QJsonObject &document, QString *error)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)
        || file.write(QJsonDocument(document).toJson(QJsonDocument::Indented)) < 0
        || !file.commit())
    {
        *error = file.errorString();
        return false;
    }
    return true;
}
}

SurfaceStyleRegistry::SurfaceStyleRegistry(const QString &userDir, QObject *parent)
    : QObject(parent)
    , m_userDir(userDir)
{
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &SurfaceStyleRegistry::reload);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, &SurfaceStyleRegistry::reload);
    reload();
}

void SurfaceStyleRegistry::reload()
{
    m_catalog.clear();
    const auto addFolder = [this](const QString &path, bool builtin) {
        const QDir dir(path);
        const auto files = dir.entryInfoList({QStringLiteral("*.json")}, QDir::Files | QDir::Readable, QDir::Name);
        for (const QFileInfo &info : files)
        {
            QByteArray data;
            QString error;
            const QString origin = builtin ? info.fileName() : info.absoluteFilePath();
            if (readFile(info.absoluteFilePath(), &data, &error))
                m_catalog.addFile(info.completeBaseName(), data, builtin, origin);
            else
                m_catalog.reportError(QStringLiteral("%1: %2").arg(origin, error));
        }
    };
    addFolder(QString::fromLatin1(builtinDir), true);
    if (!m_userDir.isEmpty())
        addFolder(m_userDir, false);
    m_catalog.resolve();
    watch();
    emit changed();
}

void SurfaceStyleRegistry::watch()
{
    if (m_userDir.isEmpty() || !QFileInfo(m_userDir).isDir())
        return;
    if (!m_watcher.directories().contains(m_userDir))
        m_watcher.addPath(m_userDir);
    // Edits in place do not change the folder, only the file.
    const auto files = QDir(m_userDir).entryInfoList({QStringLiteral("*.json")}, QDir::Files);
    QStringList paths;
    for (const QFileInfo &info : files)
        if (!m_watcher.files().contains(info.absoluteFilePath()))
            paths.append(info.absoluteFilePath());
    if (!paths.isEmpty())
        m_watcher.addPaths(paths);
}

QString SurfaceStyleRegistry::freeId(const QString &name) const
{
    QString base;
    for (const QChar c : name.toLower())
    {
        if ((c >= QLatin1Char('a') && c <= QLatin1Char('z')) || (c >= QLatin1Char('0') && c <= QLatin1Char('9')))
            base.append(c);
        else if (!base.isEmpty() && !base.endsWith(QLatin1Char('-')))
            base.append(QLatin1Char('-'));
    }
    while (base.endsWith(QLatin1Char('-')))
        base.chop(1);
    base = base.left(48);
    if (base.isEmpty())
        base = QStringLiteral("style");
    const auto taken = [this](const QString &id) {
        return m_catalog.find(id) || QFileInfo::exists(QDir(m_userDir).filePath(id + suffix))
            || QFileInfo::exists(QDir(QString::fromLatin1(builtinDir)).filePath(id + suffix));
    };
    QString id = base;
    for (int n = 2; taken(id); ++n)
        id = QStringLiteral("%1-%2").arg(base).arg(n);
    return id;
}

bool SurfaceStyleRegistry::save(const QString &id, const QJsonObject &document, QString *error)
{
    const auto *existing = m_catalog.find(id);
    if (existing && existing->builtin)
    {
        *error = QStringLiteral("built-in styles cannot be changed");
        return false;
    }
    if (!m_catalog.check(id, document, error))
        return false;
    if (!QDir().mkpath(m_userDir))
    {
        *error = QStringLiteral("cannot create %1").arg(m_userDir);
        return false;
    }
    const QString path = QDir(m_userDir).filePath(id + suffix);
    // check() sees this style alone: the styles based on it are only
    // checked again by the reload. If one of them stops working, put the
    // former file back.
    QSet<QString> usable;
    for (const SurfaceStyle &style : m_catalog.styles())
        usable.insert(style.id);
    QByteArray former;
    const bool existed = QFileInfo::exists(path);
    if (existed && !readFile(path, &former, error))
        return false;
    if (!writeFile(path, document, error))
        return false;
    reload();
    QStringList broken;
    for (const QString &other : std::as_const(usable))
        if (other != id && !m_catalog.find(other))
            broken.append(other);
    if (broken.isEmpty())
        return true;
    broken.sort();
    if (existed)
    {
        QSaveFile file(path);
        if (file.open(QIODevice::WriteOnly))
        {
            file.write(former);
            file.commit();
        }
    }
    else
        QFile::remove(path);
    reload();
    *error = QStringLiteral("styles based on it would stop working: %1").arg(broken.join(QStringLiteral(", ")));
    return false;
}

bool SurfaceStyleRegistry::remove(const QString &id, QString *error)
{
    const auto *style = m_catalog.find(id);
    const QString path = QDir(m_userDir).filePath(id + suffix);
    if ((style && style->builtin) || !SurfaceStyleCatalog::isValidId(id))
    {
        *error = QStringLiteral("built-in styles cannot be deleted");
        return false;
    }
    QStringList children;
    for (const SurfaceStyle &other : m_catalog.styles())
        if (other.base == id)
            children.append(other.id);
    if (!children.isEmpty())
    {
        *error = QStringLiteral("other styles are based on it: %1").arg(children.join(QStringLiteral(", ")));
        return false;
    }
    if (!QFile::remove(path))
    {
        *error = QStringLiteral("cannot delete %1").arg(path);
        return false;
    }
    reload();
    return true;
}

QString SurfaceStyleRegistry::import(const QString &path, QString *error)
{
    QByteArray data;
    if (!readFile(path, &data, error))
        return {};
    QJsonParseError parseError;
    const auto json = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError || !json.isObject())
    {
        *error = parseError.error != QJsonParseError::NoError
            ? QStringLiteral("not valid JSON at character %1 (%2)").arg(parseError.offset).arg(parseError.errorString())
            : QStringLiteral("the file must hold one JSON object");
        return {};
    }
    SurfaceStyle probe;
    const auto name = json.object().value(QLatin1String("name"));
    probe.names = name.isObject() ? name.toObject() : QJsonObject{{QStringLiteral("en"), name.toString()}};
    probe.id = QFileInfo(path).completeBaseName();
    const QString id = freeId(probe.name(QStringLiteral("en")));
    if (!save(id, json.object(), error))
        return {};
    return id;
}

bool SurfaceStyleRegistry::exportTo(const QString &id, const QString &path, QString *error) const
{
    const auto *style = m_catalog.find(id);
    if (!style)
    {
        *error = QStringLiteral("no style \"%1\"").arg(id);
        return false;
    }
    return writeFile(path, style->standalone(), error);
}
