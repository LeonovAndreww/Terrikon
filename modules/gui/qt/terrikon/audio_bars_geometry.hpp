// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef TERRIKON_AUDIO_BARS_GEOMETRY_HPP
#define TERRIKON_AUDIO_BARS_GEOMETRY_HPP

#include <QtTypes>

#include <algorithm>

namespace terrikon
{

// Shared by the realtime scene graph and the sample painter. Receives
// normalized bands only; never samples a player or the audio tap itself.
class AudioBarsGeometry
{
public:
    AudioBarsGeometry(qreal width, qreal height, int bands, bool fill)
        : m_slot((width - 2 * margin) / bands)
        , m_top(fill ? height - 12 : height * .24)
        , m_base(height - 2)
    {}

    qreal x(int band) const { return margin + (band + .5) * m_slot; }
    qreal halfWidth() const { return std::max(.8, m_slot * .32); }
    qreal base() const { return m_base; }
    qreal tip(float level) const { return m_base - 2 - level * m_top; }
    qreal peak(float level) const { return m_base - 6 - level * m_top; }

private:
    static constexpr qreal margin = 3;
    qreal m_slot, m_top, m_base;
};

}

#endif
