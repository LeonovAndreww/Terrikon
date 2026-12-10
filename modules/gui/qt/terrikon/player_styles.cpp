// SPDX-License-Identifier: GPL-2.0-or-later

#include "player_styles.hpp"

#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QUuid>

#include <algorithm>
#include <cmath>
#include <utility>

namespace Terrikon
{
namespace
{
constexpr auto MaxBytes = 64 * 1024;
constexpr auto MaxCustomStyles = 128;
constexpr auto Version = 1;

QString modeName(PlayerStyle::Mode mode)
{
    switch (mode)
    {
    case PlayerStyle::Mono: return QStringLiteral("mono");
    case PlayerStyle::Glass: return QStringLiteral("glass");
    case PlayerStyle::Classic: return QStringLiteral("classic");
    }
    return {};
}

bool fail(QString &error, const QString &message)
{
    error = message;
    return false;
}

bool validId(const QString &id)
{
    static const QRegularExpression pattern(QStringLiteral("\\A[a-z0-9][a-z0-9-]{0,63}\\z"));
    return pattern.match(id).hasMatch();
}

double luminance(double red, double green, double blue)
{
    const auto linear = [](double s) {
        return s <= .04045 ? s / 12.92 : std::pow((s + .055) / 1.055, 2.4);
    };
    return .2126 * linear(red) + .7152 * linear(green) + .0722 * linear(blue);
}

bool readable(const PlayerStyle &style)
{
    // Validate worst-case white artwork at the interior of the material.
    // Gloss and outlining are decorative edge treatments, not text roles.
    const auto tint = [&style](double c) { return 1 - (1 - c) * style.tint.alphaF(); };
    const auto secondary = luminance(213. / 255, 213. / 255, 213. / 255);
    const auto background = luminance(tint(style.tint.redF()), tint(style.tint.greenF()),
                                      tint(style.tint.blueF()));
    const auto hover = [](double channel) { return channel + (1 - channel) * .12; };
    const QColor f = style.fallback;
    const auto hoverBg = luminance(hover(f.redF()), hover(f.greenF()), hover(f.blueF()));
    const auto flatBg = luminance(f.redF(), f.greenF(), f.blueF());
    return (secondary + .05) / (std::max(background, flatBg) + .05) >= 4.5
        && 1.05 / (hoverBg + .05) >= 4.5;
}
} // namespace

QVariantMap PlayerStyle::tokens() const
{
    return {{QStringLiteral("mono"), mode == Mono}, {QStringLiteral("glass"), mode == Glass},
            {QStringLiteral("tint"), tint}, {QStringLiteral("fallback"), fallback},
            {QStringLiteral("rim"), rim}, {QStringLiteral("band"), band},
            {QStringLiteral("displacement"), displacement}, {QStringLiteral("specular"), specular},
            {QStringLiteral("radius"), radius}};
}

QJsonObject PlayerStyle::surface() const
{
    return {{QStringLiteral("mode"), modeName(mode)},
            {QStringLiteral("tint"), QJsonArray{tint.redF(), tint.greenF(), tint.blueF(), tint.alphaF()}},
            {QStringLiteral("fallback"), fallback.name()},
            {QStringLiteral("rim"), rim}, {QStringLiteral("band"), band},
            {QStringLiteral("displacement"), displacement}, {QStringLiteral("specular"), specular},
            {QStringLiteral("radius"), radius}};
}

PlayerStyles::PlayerStyles(QString directory, QString resource)
    : m_directory(std::move(directory)), m_resource(std::move(resource))
{
    reload();
}

QJsonObject PlayerStyles::read(const QString &file, QString &error)
{
    error.clear();
    QFile input(file);
    if (!input.open(QIODevice::ReadOnly))
    {
        error = input.errorString();
        return {};
    }
    if (input.size() > MaxBytes)
    {
        error = QStringLiteral("Style file is larger than 64 KiB.");
        return {};
    }
    QJsonParseError parse;
    const auto doc = QJsonDocument::fromJson(input.read(MaxBytes + 1), &parse);
    if (parse.error != QJsonParseError::NoError || !doc.isObject())
    {
        error = parse.error != QJsonParseError::NoError ? parse.errorString()
                                                       : QStringLiteral("Expected a JSON object.");
        return {};
    }
    return doc.object();
}

bool PlayerStyles::write(const QString &file, const QJsonObject &object, QString &error)
{
    QSaveFile output(file);
    const auto bytes = QJsonDocument(object).toJson();
    if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit())
        return fail(error, output.errorString());
    return true;
}

bool PlayerStyles::parseRecord(const QJsonObject &object, Record &record, QString &error)
{
    record.id = object.value(QStringLiteral("id")).toString();
    record.name = object.value(QStringLiteral("name")).toString().trimmed();
    const auto parent = object.value(QStringLiteral("extends"));
    record.parent = parent.toString(classicId());
    const auto surface = object.value(QStringLiteral("surface"));
    if (!validId(record.id))
        return fail(error, QStringLiteral("Invalid style identifier."));
    if (record.name.isEmpty() || record.name.size() > 64
        || std::any_of(record.name.cbegin(), record.name.cend(),
                       [](QChar c) { return !c.isPrint(); }))
        return fail(error, QStringLiteral("Use a style name between 1 and 64 printable characters."));
    if ((!parent.isUndefined() && !parent.isString()) || !validId(record.parent))
        return fail(error, QStringLiteral("Invalid base style identifier."));
    if (!surface.isUndefined() && !surface.isObject())
        return fail(error, QStringLiteral("The surface must be a JSON object."));
    record.surface = surface.toObject();
    return true;
}

bool PlayerStyles::parseSurface(const QJsonObject &surface, const PlayerStyle &base,
                                PlayerStyle &result, QString &error) const
{
    error.clear();
    result = base;
    for (auto it = surface.constBegin(); it != surface.constEnd(); ++it)
    {
        const auto &key = it.key();
        const auto &value = it.value();
        if (key == QLatin1String("mode"))
        {
            if (value == QJsonValue(QStringLiteral("classic"))) result.mode = PlayerStyle::Classic;
            else if (value == QJsonValue(QStringLiteral("mono"))) result.mode = PlayerStyle::Mono;
            else if (value == QJsonValue(QStringLiteral("glass"))) result.mode = PlayerStyle::Glass;
            else return fail(error, QStringLiteral("Unknown surface mode."));
        }
        else if (key == QLatin1String("tint"))
        {
            const auto channels = value.toArray();
            if (channels.size() != 4 || std::any_of(channels.cbegin(), channels.cend(),
                [](const QJsonValue &x) { return !x.isDouble() || x.toDouble() < 0 || x.toDouble() > 1; }))
                return fail(error, QStringLiteral("Tint must have four RGBA components from 0 to 1."));
            result.tint = QColor::fromRgbF(channels[0].toDouble(), channels[1].toDouble(),
                                           channels[2].toDouble(), channels[3].toDouble());
        }
        else if (key == QLatin1String("fallback"))
        {
            static const QRegularExpression rgb(QStringLiteral("\\A#[0-9a-fA-F]{6}\\z"));
            if (!rgb.match(value.toString()).hasMatch())
                return fail(error, QStringLiteral("Fallback color must be in #RRGGBB form."));
            result.fallback = QColor(value.toString());
        }
        else
        {
            double *target = nullptr;
            double minimum = 0, maximum = 1;
            if (key == QLatin1String("rim")) target = &result.rim;
            else if (key == QLatin1String("band")) { target = &result.band; maximum = 24; }
            else if (key == QLatin1String("displacement")) { target = &result.displacement; maximum = 12; }
            else if (key == QLatin1String("specular")) { target = &result.specular; maximum = .2; }
            else if (key == QLatin1String("radius")) { target = &result.radius; minimum = 2; maximum = 32; }
            else return fail(error, QStringLiteral("Unknown surface parameter: %1").arg(key));
            const auto number = value.toDouble(-1);
            if (!std::isfinite(number) || number < minimum || number > maximum)
                return fail(error, QStringLiteral("Invalid value for %1 (%2 to %3).").arg(key)
                                  .arg(minimum).arg(maximum));
            *target = number;
        }
    }
    if (result.mode == PlayerStyle::Glass && !readable(result))
        return fail(error, QStringLiteral("Glass tint or fallback is too light for 4.5:1 text contrast."));
    return true;
}

const PlayerStyles::Entry *PlayerStyles::find(const QString &id) const
{
    const auto it = std::find_if(m_styles.cbegin(), m_styles.cend(),
                                 [&id](const Entry &entry) { return entry.id == id; });
    return it == m_styles.cend() ? nullptr : &*it;
}

const PlayerStyles::Entry &PlayerStyles::style(const QString &id) const
{
    if (const auto *p = find(id))
        return *p;
    if (const auto *p = find(classicId()))
        return *p;
    static const Entry fallback{classicId(), QStringLiteral("Classic"), {}, {}, {}, true};
    return fallback;
}

void PlayerStyles::reload()
{
    m_styles.clear();
    m_errors.clear();
    QHash<QString, Record> pending;
    QStringList order;
    const auto stage = [&](const QJsonObject &data, const QString &file, bool builtin) {
        Record r;
        r.file = file;
        r.builtin = builtin;
        QString error;
        if (!parseRecord(data, r, error) || pending.contains(r.id))
        {
            m_errors.append(QStringLiteral("%1: %2").arg(file,
                error.isEmpty() ? QStringLiteral("Duplicate style identifier: %1").arg(r.id) : error));
            return;
        }
        if (builtin && r.id == classicId())
            r.parent.clear();
        order.append(r.id);
        pending.insert(r.id, r);
    };

    QString err;
    const auto builtins = read(m_resource, err);
    if (builtins.value(QStringLiteral("version")) == QJsonValue(Version)
        && builtins.value(QStringLiteral("styles")).isArray())
    {
        for (const auto &item : builtins.value(QStringLiteral("styles")).toArray())
            stage(item.toObject(), m_resource, true);
    }
    else
        m_errors.append(QStringLiteral("%1: %2").arg(m_resource,
            err.isEmpty() ? QStringLiteral("Unsupported catalog version.") : err));
    // Protect the default even if the packaged document is unavailable.
    if (!pending.contains(classicId()))
        stage({{QStringLiteral("id"), classicId()}, {QStringLiteral("name"), QStringLiteral("Classic")}},
              m_resource, true);

    if (!m_directory.isEmpty())
    {
        const auto files = QDir(m_directory).entryInfoList({QStringLiteral("*.json")},
            QDir::Files | QDir::NoSymLinks, QDir::Name);
        if (files.size() > MaxCustomStyles)
            m_errors.append(QStringLiteral("Only the first 128 custom styles are loaded."));
        for (const auto &file : files.mid(0, MaxCustomStyles))
        {
            err.clear();
            const auto object = read(file.absoluteFilePath(), err);
            if (object.value(QStringLiteral("version")) != QJsonValue(Version))
                m_errors.append(QStringLiteral("%1: %2").arg(file.fileName(),
                    err.isEmpty() ? QStringLiteral("Unsupported style version.") : err));
            else
                stage(object, file.absoluteFilePath(), false);
        }
    }

    QHash<QString, PlayerStyle> resolved;
    QSet<QString> visiting;
    QSet<QString> rejected;
    const auto resolve = [&](auto &&self, const QString &id) -> bool {
        if (resolved.contains(id))
            return true;
        if (rejected.contains(id) || visiting.contains(id) || !pending.contains(id))
            return false;
        const auto &record = pending[id];
        visiting.insert(id);
        QString error;
        PlayerStyle result;
        if (!record.parent.isEmpty() && !self(self, record.parent))
            error = QStringLiteral("Missing or cyclic base style: %1.").arg(record.parent);
        else
            parseSurface(record.surface, resolved.value(record.parent), result, error);
        visiting.remove(id);
        if (!error.isEmpty())
        {
            m_errors.append(QStringLiteral("%1 (%2): %3").arg(record.name, record.file, error));
            rejected.insert(id);
            return false;
        }
        resolved.insert(id, result);
        return true;
    };
    for (const auto &id : order)
        if (resolve(resolve, id))
        {
            const auto &record = pending[id];
            m_styles.append({id, record.name, record.parent, record.file, resolved.value(id), record.builtin});
        }
    if (!find(classicId()))
        m_styles.prepend(style(classicId()));
}

QString PlayerStyles::newId() const
{
    return QStringLiteral("user-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString PlayerStyles::saveStyle(const QString &requestedId, const QString &name, const QString &base,
                                const QJsonObject &surface, QString &error)
{
    error.clear();
    const auto *parent = find(base);
    const auto *existing = find(requestedId);
    const auto id = existing ? existing->id : newId();
    if ((!requestedId.isEmpty() && (!existing || existing->builtin)) || !parent)
    {
        error = QStringLiteral("Select an existing base and a writable custom style.");
        return {};
    }
    for (auto *p = parent; p; p = find(p->parent))
        if (p == existing)
        {
            error = QStringLiteral("A style cannot inherit from itself.");
            return {};
        }
    const auto object = QJsonObject{{QStringLiteral("version"), Version}, {QStringLiteral("id"), id},
        {QStringLiteral("name"), name}, {QStringLiteral("extends"), base}, {QStringLiteral("surface"), surface}};
    Record record;
    PlayerStyle merged;
    if (!parseRecord(object, record, error) || !parseSurface(surface, parent->style, merged, error))
        return {};
    if (m_directory.isEmpty() || !QDir().mkpath(m_directory))
    {
        error = QStringLiteral("Cannot create the Terrikon styles directory.");
        return {};
    }
    const QString file = existing ? existing->file : QDir(m_directory).filePath(id + QStringLiteral(".json"));
    if (!existing && QDir(m_directory).entryList({QStringLiteral("*.json")},
            QDir::Files | QDir::NoSymLinks).size() >= MaxCustomStyles)
    {
        error = QStringLiteral("The profile already has 128 custom style files.");
        return {};
    }
    if (!write(file, object, error))
        return {};
    reload();
    return id;
}

QString PlayerStyles::importStyle(const QString &file, QString &error)
{
    auto object = read(file, error);
    if (!error.isEmpty())
        return {};
    if (object.value(QStringLiteral("version")) != QJsonValue(Version))
    {
        error = QStringLiteral("Unsupported style version.");
        return {};
    }
    Record record;
    if (!parseRecord(object, record, error))
        return {};
    return saveStyle({}, record.name, record.parent, record.surface, error);
}

bool PlayerStyles::exportStyle(const QString &id, const QString &file, QString &error) const
{
    error.clear();
    const auto *entry = find(id);
    if (!entry)
        return fail(error, QStringLiteral("Style no longer exists."));
    return write(file, {{QStringLiteral("version"), Version}, {QStringLiteral("id"), entry->id},
        {QStringLiteral("name"), entry->name}, {QStringLiteral("surface"), entry->style.surface()}}, error);
}

bool PlayerStyles::removeStyle(const QString &id, QString &error)
{
    error.clear();
    const auto *entry = find(id);
    if (!entry || entry->builtin)
        return fail(error, QStringLiteral("Only custom styles can be removed."));
    for (const auto &dependent : m_styles)
        if (dependent.parent == id)
            return fail(error, QStringLiteral("The style %1 still uses this base.").arg(dependent.name));
    QFile file(entry->file);
    if (!file.remove())
        return fail(error, file.errorString());
    reload();
    return true;
}
} // namespace Terrikon
