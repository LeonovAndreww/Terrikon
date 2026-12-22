/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_LYRICS_QUERY_HPP
#define TERRIKON_LYRICS_QUERY_HPP

#include <QList>
#include <QPair>
#include <QUrl>

namespace terrikon {

using LyricsQuery = QList<QPair<QString, QString>>;

inline void setLyricsQuery(QUrl &url, const LyricsQuery &fields)
{
    // LRCLIB parses the query as form data, so a literal plus has to be
    // escaped. Encode raw metadata once, including any literal percent signs.
    QByteArray encoded;
    for (const auto &[key, value] : fields)
    {
        if (!encoded.isEmpty())
            encoded += '&';
        encoded += QUrl::toPercentEncoding(key);
        encoded += '=';
        encoded += QUrl::toPercentEncoding(value);
    }
    url.setQuery(QString::fromLatin1(encoded), QUrl::StrictMode);
}

}

#endif
