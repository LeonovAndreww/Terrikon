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
#ifndef TERRIKON_SURFACE_STYLE_REGISTRY_HPP
#define TERRIKON_SURFACE_STYLE_REGISTRY_HPP

#include "surface_style.hpp"

#include <QFileSystemWatcher>
#include <QObject>

// Built-in styles come from ":/surface-styles", the user's from a folder of
// the profile. Both are plain JSON files; the folder is watched for changes.
class SurfaceStyleRegistry : public QObject
{
    Q_OBJECT
public:
    explicit SurfaceStyleRegistry(const QString &userDir, QObject *parent = nullptr);

    static constexpr const char *builtinDir = ":/surface-styles";

    void reload();
    const SurfaceStyleCatalog &catalog() const { return m_catalog; }
    QString userDir() const { return m_userDir; }

    // A free id for a new user style named `name`.
    QString freeId(const QString &name) const;
    // Saves (creates or replaces) a user style after checking it.
    bool save(const QString &id, const QJsonObject &document, QString *error);
    bool remove(const QString &id, QString *error);
    // Copies a checked file into the user folder; returns the new style id.
    QString import(const QString &path, QString *error);
    // Writes a standalone file, so it does not depend on the styles here.
    bool exportTo(const QString &id, const QString &path, QString *error) const;

signals:
    void changed();

private:
    void watch();

    QString m_userDir;
    SurfaceStyleCatalog m_catalog;
    QFileSystemWatcher m_watcher;
};

#endif
