/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_MEDIA_FOLDER_PATTERNS_HPP
#define TERRIKON_MEDIA_FOLDER_PATTERNS_HPP

#include <QStringList>

#include <vlc_common.h>
#include <vlc_interface.h>

namespace terrikon {

inline const QStringList &audioPatterns()
{
    static const auto patterns = QString::fromLatin1(EXTENSIONS_AUDIO).split(QLatin1Char(';'), Qt::SkipEmptyParts);
    return patterns;
}

inline const QStringList &videoPatterns()
{
    static const auto patterns = [] {
        auto video = QString::fromLatin1(EXTENSIONS_VIDEO).split(QLatin1Char(';'), Qt::SkipEmptyParts);
        // File dialogs can open disc images explicitly, but these are not
        // neighboring videos. Formats shared with audio keep audio priority.
        video.removeAll(QStringLiteral("*.iso"));
        video.removeAll(QStringLiteral("*.bin"));
        for (const auto &audio : audioPatterns())
            video.removeAll(audio);
        return video;
    }();
    return patterns;
}

}

#endif
