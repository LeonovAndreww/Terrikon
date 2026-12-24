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
#include "surface_style.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QObject>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>

// As in qt.hpp, which would need the whole interface here
#define qtr(text) QObject::tr(text)

namespace
{
constexpr double minimumTextContrast = 4.5;
constexpr int maximumInheritanceDepth = 8;

// Every key a document may hold, with the sections it may appear in.
const QStringList topLevelKeys = {
    QStringLiteral("schema"), QStringLiteral("name"), QStringLiteral("description"),
    QStringLiteral("base"), QStringLiteral("order"), QStringLiteral("surface"),
    QStringLiteral("notice"), QStringLiteral("glass"), QStringLiteral("text"),
    QStringLiteral("options"), QStringLiteral("sheets"),
};

// Child values replace their base's; objects merge key by key, and null
// (only meaningful for "glass") removes what the base had.
QJsonObject overlay(QJsonObject base, const QJsonObject &child)
{
    for (auto it = child.begin(); it != child.end(); ++it)
    {
        const auto inherited = base.value(it.key());
        if (it.value().isObject() && inherited.isObject())
            base.insert(it.key(), overlay(inherited.toObject(), it.value().toObject()));
        else
            base.insert(it.key(), it.value());
    }
    return base;
}

class Reader
{
public:
    explicit Reader(const QJsonObject &root) : m_root(root) {}

    QString error;

    QJsonObject section(const char *name, const QStringList &keys)
    {
        const auto value = m_root.value(QLatin1String(name));
        if (!value.isObject())
        {
            fail(qtr("\"%1\" must be an object").arg(QLatin1String(name)));
            return {};
        }
        const auto object = value.toObject();
        for (auto it = object.begin(); it != object.end(); ++it)
            if (!keys.contains(it.key()))
                fail(qtr("unknown parameter \"%1.%2\"").arg(QLatin1String(name), it.key()));
        return object;
    }

    QColor color(const QJsonObject &object, const char *section, const char *key)
    {
        static const QRegularExpression hex(QStringLiteral("^#([0-9a-fA-F]{3}|[0-9a-fA-F]{6})$"));
        const auto value = object.value(QLatin1String(key));
        if (!value.isString() || !hex.match(value.toString()).hasMatch())
        {
            fail(qtr("\"%1.%2\" must be a color written as \"#rrggbb\"")
                 .arg(QLatin1String(section), QLatin1String(key)));
            return Qt::black;
        }
        return QColor::fromString(value.toString());
    }

    double number(const QJsonObject &object, const char *section, const char *key,
                  double minimum, double maximum)
    {
        const auto value = object.value(QLatin1String(key));
        if (!value.isDouble() || !std::isfinite(value.toDouble())
            || value.toDouble() < minimum || value.toDouble() > maximum)
        {
            fail(qtr("\"%1.%2\" must be a number from %3 to %4")
                 .arg(QLatin1String(section), QLatin1String(key)).arg(minimum).arg(maximum));
            return minimum;
        }
        return value.toDouble();
    }

    bool boolean(const QJsonObject &object, const char *section, const char *key)
    {
        const auto value = object.value(QLatin1String(key));
        if (!value.isBool())
            fail(qtr("\"%1.%2\" must be true or false")
                 .arg(QLatin1String(section), QLatin1String(key)));
        return value.toBool();
    }

    void fail(const QString &message)
    {
        if (error.isEmpty())
            error = message;
    }

private:
    QJsonObject m_root;
};

QColor over(const QColor &top, double alpha, const QColor &below)
{
    const auto mix = [alpha](double a, double b) { return a * alpha + b * (1 - alpha); };
    return QColor::fromRgbF(mix(top.redF(), below.redF()), mix(top.greenF(), below.greenF()),
                            mix(top.blueF(), below.blueF()));
}

// Checks the parts every file needs on its own, before inheritance.
QString checkDocument(const QJsonObject &document)
{
    const auto schema = document.value(QLatin1String("schema"));
    if (!schema.isDouble() || schema.toDouble() != std::floor(schema.toDouble()) || schema.toDouble() < 1)
        return qtr("\"schema\" must be the format version (%1)").arg(SurfaceStyle::schemaVersion);
    if (schema.toInt() > SurfaceStyle::schemaVersion)
        return qtr("made for a newer Terrikon (format version %1, this one reads %2)")
               .arg(schema.toInt()).arg(SurfaceStyle::schemaVersion);

    const auto name = document.value(QLatin1String("name"));
    if (name.isObject())
    {
        const auto names = name.toObject();
        if (!names.value(QLatin1String("en")).isString())
            return qtr("\"name\" needs at least an \"en\" entry");
        for (auto it = names.begin(); it != names.end(); ++it)
            if (!it.value().isString() || it.value().toString().trimmed().isEmpty())
                return qtr("\"name.%1\" must be a text").arg(it.key());
    }
    else if (!name.isString() || name.toString().trimmed().isEmpty())
        return qtr("\"name\" must be a text");

    for (auto it = document.begin(); it != document.end(); ++it)
        if (!topLevelKeys.contains(it.key()))
            return qtr("unknown parameter \"%1\"").arg(it.key());
    if (document.contains(QLatin1String("base")) && !document.value(QLatin1String("base")).isString())
        return qtr("\"base\" must be the id of another style");
    if (document.contains(QLatin1String("order")) && !document.value(QLatin1String("order")).isDouble())
        return qtr("\"order\" must be a number");
    return {};
}
}

QString SurfaceStyle::name(const QString &locale) const
{
    const auto lookup = [this](const QString &key) {
        return names.value(key).toString();
    };
    QString result = lookup(locale);
    if (result.isEmpty())
        result = lookup(locale.section(QLatin1Char('_'), 0, 0));
    if (result.isEmpty())
        result = lookup(QStringLiteral("en"));
    return result.isEmpty() ? id : result;
}

double SurfaceStyle::minimumContrast() const
{
    using C = SurfaceStyleCatalog;
    double result = std::min({C::contrast(primaryText, surfaceColor),
                              C::contrast(secondaryText, surfaceColor),
                              C::contrast(primaryText, noticeColor)});
    if (glass)
        result = std::min(result, C::contrast(primaryText, over(tint, tint.alphaF(), Qt::white)));
    return result;
}

QVariantMap SurfaceStyle::toVariant() const
{
    return {
        {QStringLiteral("id"), id},
        {QStringLiteral("surfaceColor"), surfaceColor},
        {QStringLiteral("followsOpacity"), followsOpacity},
        {QStringLiteral("outline"), outline},
        {QStringLiteral("radius"), radius},
        {QStringLiteral("compactRadius"), compactRadius},
        {QStringLiteral("noticeColor"), noticeColor},
        {QStringLiteral("glass"), glass},
        {QStringLiteral("tint"), glass ? tint : QColor(Qt::transparent)},
        {QStringLiteral("band"), glass ? band : 0.},
        {QStringLiteral("displacement"), glass ? displacement : 0.},
        {QStringLiteral("highlight"), glass ? highlight : 0.},
        {QStringLiteral("primaryText"), primaryText},
        {QStringLiteral("secondaryText"), secondaryText},
        {QStringLiteral("optionFill"), optionFill},
        {QStringLiteral("optionHover"), optionHover},
        {QStringLiteral("neutralSheets"), neutralSheets},
    };
}

QJsonObject SurfaceStyle::standalone() const
{
    QJsonObject result = resolved;
    result.remove(QLatin1String("base"));
    result.remove(QLatin1String("order"));
    result.insert(QLatin1String("schema"), schemaVersion);
    return result;
}

double SurfaceStyleCatalog::contrast(const QColor &a, const QColor &b)
{
    const auto luminance = [](const QColor &c) {
        const auto channel = [](double v) {
            return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * channel(c.redF()) + 0.7152 * channel(c.greenF()) + 0.0722 * channel(c.blueF());
    };
    const double la = luminance(a), lb = luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

bool SurfaceStyleCatalog::isValidId(const QString &id)
{
    static const QRegularExpression pattern(QStringLiteral("^[a-z0-9][a-z0-9_-]{0,63}$"));
    return pattern.match(id).hasMatch();
}

void SurfaceStyleCatalog::clear()
{
    m_sources.clear();
    m_styles.clear();
    m_errors.clear();
}

void SurfaceStyleCatalog::addFile(const QString &id, const QByteArray &data, bool builtin,
                                  const QString &origin)
{
    const auto reject = [&](const QString &message) {
        m_errors.append(QStringLiteral("%1: %2").arg(origin, message));
    };
    if (!isValidId(id))
        return reject(qtr("the file name must use only a-z, 0-9, \"-\" and \"_\""));
    for (const auto &source : std::as_const(m_sources))
        if (source.id == id)
            return reject(source.builtin
                ? qtr("\"%1\" is the name of a built-in style").arg(id)
                : qtr("another style is already called \"%1\"").arg(id));

    QJsonParseError parseError;
    const auto json = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError)
        return reject(qtr("not valid JSON at character %1 (%2)")
                      .arg(parseError.offset).arg(parseError.errorString()));
    if (!json.isObject())
        return reject(qtr("the file must hold one JSON object"));
    if (const auto problem = checkDocument(json.object()); !problem.isEmpty())
        return reject(problem);
    m_sources.append({id, json.object(), builtin, origin});
}

QJsonObject SurfaceStyleCatalog::merged(const Source &source, QStringList &chain, QString *error) const
{
    chain.append(source.id);
    const bool root = source.id == defaultId() && source.builtin;
    QString baseId = source.document.value(QLatin1String("base")).toString();
    if (baseId.isEmpty() && !root)
        baseId = defaultId();
    if (baseId.isEmpty())
        return source.document;
    if (chain.contains(baseId) || chain.size() > maximumInheritanceDepth)
    {
        *error = qtr("styles inherit from each other in a loop (%1)")
                 .arg((chain + QStringList{baseId}).join(QStringLiteral(" → ")));
        return {};
    }
    const auto base = std::find_if(m_sources.cbegin(), m_sources.cend(),
                                   [&](const Source &s) { return s.id == baseId; });
    if (base == m_sources.cend())
    {
        *error = qtr("the base style \"%1\" does not exist or could not be read").arg(baseId);
        return {};
    }
    const auto inherited = merged(*base, chain, error);
    if (!error->isEmpty())
        return {};
    // Identity never comes from the base.
    QJsonObject result = overlay(inherited, source.document);
    result.insert(QLatin1String("name"), source.document.value(QLatin1String("name")));
    if (!source.document.contains(QLatin1String("order")))
        result.remove(QLatin1String("order"));
    result.insert(QLatin1String("base"), baseId);
    return result;
}

std::optional<SurfaceStyle> SurfaceStyleCatalog::build(const Source &source, const QJsonObject &resolved,
                                                       QString *error) const
{
    Reader read(resolved);
    SurfaceStyle style;
    style.id = source.id;
    style.builtin = source.builtin;
    style.origin = source.origin;
    style.document = source.document;
    // Shown as a tooltip. Exported files keep the text of the file.
    if (const auto text = source.document.value(QLatin1String("description")).toString();
        source.builtin && !text.isEmpty())
        style.document.insert(QLatin1String("description"), QObject::tr(text.toUtf8().constData()));
    style.resolved = resolved;
    style.base = resolved.value(QLatin1String("base")).toString();
    style.order = resolved.value(QLatin1String("order")).toInt(1000);
    const auto name = resolved.value(QLatin1String("name"));
    style.names = name.isObject() ? name.toObject()
                                  : QJsonObject{{QStringLiteral("en"), name.toString().trimmed()}};

    const auto surface = read.section("surface", {QStringLiteral("color"), QStringLiteral("followsOpacity"),
        QStringLiteral("outline"), QStringLiteral("radius"), QStringLiteral("compactRadius")});
    style.surfaceColor = read.color(surface, "surface", "color");
    style.followsOpacity = read.boolean(surface, "surface", "followsOpacity");
    style.outline = read.number(surface, "surface", "outline", 0, 1);
    style.radius = read.number(surface, "surface", "radius", 0, 32);
    style.compactRadius = read.number(surface, "surface", "compactRadius", 0, 32);

    const auto notice = read.section("notice", {QStringLiteral("color")});
    style.noticeColor = read.color(notice, "notice", "color");

    const auto glass = resolved.value(QLatin1String("glass"));
    style.glass = !glass.isNull() && !glass.isUndefined();
    if (style.glass)
    {
        const auto g = read.section("glass", {QStringLiteral("tint"), QStringLiteral("tintOpacity"),
            QStringLiteral("band"), QStringLiteral("displacement"), QStringLiteral("highlight")});
        style.tint = read.color(g, "glass", "tint");
        style.tint.setAlphaF(read.number(g, "glass", "tintOpacity", 0, 1));
        style.band = read.number(g, "glass", "band", 0, 40);
        style.displacement = read.number(g, "glass", "displacement", 0, 20);
        style.highlight = read.number(g, "glass", "highlight", 0, 1);
        if (style.followsOpacity)
            read.fail(qtr("a glass surface cannot also follow the opacity settings"));
    }

    const auto text = read.section("text", {QStringLiteral("primary"), QStringLiteral("secondary")});
    style.primaryText = read.color(text, "text", "primary");
    style.secondaryText = read.color(text, "text", "secondary");

    const auto options = read.section("options", {QStringLiteral("fill"), QStringLiteral("hover")});
    style.optionFill = read.number(options, "options", "fill", 0, 1);
    style.optionHover = read.number(options, "options", "hover", 0, 1);

    const auto sheets = resolved.value(QLatin1String("sheets")).toString();
    if (sheets != QLatin1String("system") && sheets != QLatin1String("neutral"))
        read.fail(qtr("\"sheets\" must be \"system\" or \"neutral\""));
    style.neutralSheets = sheets == QLatin1String("neutral");

    if (read.error.isEmpty())
    {
        const double contrast = style.minimumContrast();
        if (contrast < minimumTextContrast)
            read.fail(qtr("text contrast %1:1 is below the required %2:1")
                      .arg(contrast, 0, 'f', 2).arg(minimumTextContrast));
    }
    if (!read.error.isEmpty())
    {
        *error = read.error;
        return std::nullopt;
    }
    return style;
}

QStringList SurfaceStyleCatalog::brokenBy(const QString &id, const QJsonObject &document) const
{
    SurfaceStyleCatalog probe;
    for (const auto &source : std::as_const(m_sources))
        if (source.id != id)
            probe.m_sources.append(source);
    if (!document.isEmpty())
        probe.m_sources.append({id, document, false, id});
    probe.resolve();
    QStringList broken;
    for (const auto &style : std::as_const(m_styles))
        if (style.id != id && !probe.find(style.id))
            broken.append(style.id);
    broken.sort();
    return broken;
}

void SurfaceStyleCatalog::resolve()
{
    m_styles.clear();
    for (const auto &source : std::as_const(m_sources))
    {
        QString error;
        QStringList chain;
        const auto resolved = merged(source, chain, &error);
        std::optional<SurfaceStyle> style;
        if (error.isEmpty())
            style = build(source, resolved, &error);
        if (style)
            m_styles.append(*style);
        else
            m_errors.append(QStringLiteral("%1: %2").arg(source.origin, error));
    }
    std::stable_sort(m_styles.begin(), m_styles.end(), [](const SurfaceStyle &a, const SurfaceStyle &b) {
        if (a.builtin != b.builtin)
            return a.builtin;
        if (a.builtin && a.order != b.order)
            return a.order < b.order;
        return a.name().localeAwareCompare(b.name()) < 0;
    });

    // Should the built-in files themselves be unusable, keep a plain opaque
    // surface rather than an invisible one.
    m_lastResort = SurfaceStyle{};
    m_lastResort.id = defaultId();
    m_lastResort.names = {{QStringLiteral("en"), QStringLiteral("Classic")}};
    m_lastResort.surfaceColor = m_lastResort.noticeColor = QColor(0x18, 0x18, 0x18);
    m_lastResort.primaryText = Qt::white;
    m_lastResort.secondaryText = QColor(0xd5, 0xd5, 0xd5);
}

const SurfaceStyle *SurfaceStyleCatalog::find(const QString &id) const
{
    const auto it = std::find_if(m_styles.cbegin(), m_styles.cend(),
                                 [&](const SurfaceStyle &s) { return s.id == id; });
    return it == m_styles.cend() ? nullptr : &*it;
}

const SurfaceStyle &SurfaceStyleCatalog::effective(const QString &id) const
{
    if (const auto *style = find(id))
        return *style;
    if (const auto *style = find(defaultId()))
        return *style;
    return m_lastResort;
}

std::optional<SurfaceStyle> SurfaceStyleCatalog::check(const QString &id, const QJsonObject &document,
                                                       QString *error) const
{
    if (!isValidId(id))
    {
        *error = qtr("invalid style id");
        return std::nullopt;
    }
    if (const auto problem = checkDocument(document); !problem.isEmpty())
    {
        *error = problem;
        return std::nullopt;
    }
    SurfaceStyleCatalog probe = *this;
    probe.m_sources.removeIf([&](const Source &s) { return s.id == id; });
    probe.m_sources.append({id, document, false, QString()});
    QStringList chain;
    QString problem;
    const auto resolved = probe.merged(probe.m_sources.constLast(), chain, &problem);
    std::optional<SurfaceStyle> style;
    if (problem.isEmpty())
        style = probe.build(probe.m_sources.constLast(), resolved, &problem);
    if (!style)
        *error = problem;
    return style;
}
