/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_CLIP_AUDIO_HPP
#define TERRIKON_CLIP_AUDIO_HPP

#include <QStringList>
#include <algorithm>

namespace terrikon {

inline int clipAacKbps(int channels, bool sizeLimited = false)
{
    // Keep the existing mono/stereo quality, then scale by channel count.
    // Unknown layouts keep the base rate; cap the policy at 7.1.
    const int channelKbps = sizeLimited ? 64 : 80;
    return channelKbps * std::clamp(channels, 2, 8);
}

inline QStringList clipAacOptions(const QList<int> &rates)
{
    QStringList args{QStringLiteral("-c:a"), QStringLiteral("aac")};
    for (qsizetype i = 0; i < rates.size(); ++i)
        args << QStringLiteral("-b:a:%1").arg(i) << QStringLiteral("%1k").arg(rates[i]);
    return args;
}

}

#endif
