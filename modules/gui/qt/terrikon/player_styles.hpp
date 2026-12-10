// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef TERRIKON_PLAYER_STYLES_HPP
#define TERRIKON_PLAYER_STYLES_HPP

#include <QColor>
#include <QJsonObject>
#include <QList>
#include <QStringList>
#include <QVariantMap>

namespace Terrikon
{

struct PlayerStyle
{
    enum Mode { Classic, Mono, Glass };
    Mode mode = Classic;
    QColor tint = QColor::fromRgbF(.08, .10, .14, .72);
    QColor fallback = QColor(QStringLiteral("#202631"));
    double rim = .10;
    double band = 0;
    double displacement = 0;
    double specular = 0;
    double radius = 10;

    QVariantMap tokens() const;
    QJsonObject surface() const;
};

class PlayerStyles
{
public:
    struct Entry
    {
        QString id;
        QString name;
        QString parent;
        QString file;
        PlayerStyle style;
        bool builtin = false;
    };

    explicit PlayerStyles(QString directory,
                          QString resource = QStringLiteral(":/terrikon/player-styles.json"));
    void reload();
    const Entry &style(const QString &id) const;
    const QList<Entry> &entries() const { return m_styles; }
    const QStringList &errors() const { return m_errors; }

    // Both file operations use a validated, versioned document. Export is
    // flattened so the recipient does not need the original base preset.
    QString importStyle(const QString &file, QString &error);
    bool exportStyle(const QString &id, const QString &file, QString &error) const;
    QString saveStyle(const QString &id, const QString &name, const QString &base,
                      const QJsonObject &surface, QString &error);
    bool removeStyle(const QString &id, QString &error);
    bool parseSurface(const QJsonObject &surface, const PlayerStyle &base,
                      PlayerStyle &style, QString &error) const;

    static QString classicId() { return QStringLiteral("classic"); }

private:
    struct Record
    {
        QString id;
        QString name;
        QString parent;
        QString file;
        QJsonObject surface;
        bool builtin = false;
    };

    const Entry *find(const QString &id) const;
    static bool parseRecord(const QJsonObject &object, Record &record, QString &error);
    static QJsonObject read(const QString &file, QString &error);
    static bool write(const QString &file, const QJsonObject &object, QString &error);
    QString newId() const;

    QString m_directory;
    QString m_resource;
    QList<Entry> m_styles;
    QStringList m_errors;
};

} // namespace Terrikon

#endif
