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
#ifndef TERRIKON_SURFACE_STYLE_HPP
#define TERRIKON_SURFACE_STYLE_HPP

// Player surface styles described by JSON files (see style/surfaces/README.md).
// This part only depends on QtCore and QtGui so that tests can build it alone.

#include <QColor>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantMap>

#include <optional>

struct SurfaceStyle
{
    static constexpr int schemaVersion = 1;

    QString id;
    QJsonObject names;      // locale -> name; "en" is the fallback
    QString base;           // empty for the root style
    bool builtin = false;
    int order = 1000;
    QString origin;         // file the style comes from
    QJsonObject document;   // the file as written (inherits from `base`),
                            // with the description of a built-in style translated
    QJsonObject resolved;   // complete parameters after inheritance

    // Resolved parameters, see README.md for their meaning.
    QColor surfaceColor;
    bool followsOpacity = false;
    double outline = 0.1;
    double radius = 10;
    double compactRadius = 8;
    QColor noticeColor;
    bool glass = false;
    QColor tint;            // with tintOpacity as alpha
    double band = 0;
    double displacement = 0;
    double highlight = 0;
    QColor primaryText;
    QColor secondaryText;
    double optionFill = 0.09;
    double optionHover = 0.18;
    bool neutralSheets = false;

    QString name(const QString &locale = QString()) const;
    // Whether the material can show anything of what lies behind it.
    bool translucent() const { return glass || followsOpacity; }
    // Lowest contrast of primary and secondary text on its surfaces, at the
    // worst backdrop (white) and full transparency.
    double minimumContrast() const;
    // Values handed to PlayerSurfaceTokens.qml.
    QVariantMap toVariant() const;
    // A complete, standalone document (no base), as used for export.
    QJsonObject standalone() const;
};

class SurfaceStyleCatalog
{
public:
    static QString defaultId() { return QStringLiteral("classic"); }
    static double contrast(const QColor &a, const QColor &b);
    static bool isValidId(const QString &id);

    void clear();
    // Adds a raw file. The style id is the file's base name. Problems are
    // recorded in errors() and the file is left out; nothing throws.
    void addFile(const QString &id, const QByteArray &data, bool builtin, const QString &origin);
    void reportError(const QString &message) { m_errors.append(message); }
    // Resolves inheritance and checks every style added so far.
    void resolve();

    const QList<SurfaceStyle> &styles() const { return m_styles; }
    const SurfaceStyle *find(const QString &id) const;
    // The style to use for `id`: falls back to the default style.
    const SurfaceStyle &effective(const QString &id) const;
    const QStringList &errors() const { return m_errors; }

    // Parses and checks a standalone document against the resolved catalog
    // without adding it. Returns the style or puts a message in `error`.
    std::optional<SurfaceStyle> check(const QString &id, const QJsonObject &document, QString *error) const;
    // The usable styles that would stop working if `id` became `document`
    // (an empty document: if it were deleted). Nothing is changed.
    QStringList brokenBy(const QString &id, const QJsonObject &document) const;

private:
    struct Source
    {
        QString id;
        QJsonObject document;
        bool builtin;
        QString origin;
    };
    std::optional<SurfaceStyle> build(const Source &source, const QJsonObject &resolved, QString *error) const;
    QJsonObject merged(const Source &source, QStringList &chain, QString *error) const;

    QList<Source> m_sources;
    QList<SurfaceStyle> m_styles;
    QStringList m_errors;
    SurfaceStyle m_lastResort;
};

#endif
