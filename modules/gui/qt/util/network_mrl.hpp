/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_NETWORK_MRL_HPP
#define TERRIKON_NETWORK_MRL_HPP

#include <QString>
#include <QUrl>
#include <optional>
#include <cstdlib>
#include <vlc_common.h>
#include <vlc_url.h>

namespace terrikon {

// VLC's access/demux:// syntax is not an RFC URI scheme. Recognize only
// the supported network TS combinations, leaving other input handling
// unchanged. An engaged empty result means invalid recognized input.
inline std::optional<QString> fixNetworkMrl(const QString &text)
{
    const qsizetype delimiter = text.indexOf(QLatin1String("://"));
    const QString prefix = delimiter < 0 ? QString() : text.left(delimiter);
    QString access;
    if (prefix == QLatin1String("http/ts"))
        access = QStringLiteral("http");
    else if (prefix == QLatin1String("https/ts"))
        access = QStringLiteral("https");
    else if (prefix == QLatin1String("udp/ts"))
        access = QStringLiteral("udp");
    else
        return std::nullopt;

    for (QChar c : text)
        if (c.unicode() < 0x20 || c.unicode() == 0x7f)
            return QString();

    // Validate and fix the underlying URL using the same core function
    // used for normal network inputs; reinsert the demux after escaping.
    const QString standard = access + text.sliced(delimiter);
    const QUrl url(standard);
    if (!url.isValid() || url.scheme() != access ||
        (access != QLatin1String("udp") && url.host().isEmpty()))
        return QString();
    char *fixed = vlc_uri_fixup(standard.toUtf8().constData());
    if (!fixed)
        return QString();
    QString result = QString::fromUtf8(fixed);
    free(fixed);
    result.insert(access.size(), QStringLiteral("/ts"));
    return result;
}

} // namespace terrikon
#endif
