/*****************************************************************************
 * waveform_peaks.hpp: bounded waveform storage and cache validation
 *****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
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

#ifndef TERRIKON_WAVEFORM_PEAKS_HPP
#define TERRIKON_WAVEFORM_PEAKS_HPP

#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QVector>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace terrikon {

inline constexpr qsizetype waveformPeakLimit = 131072;

inline void appendWaveformPeak(QVector<float> &bins, float peak, quint64 &samplesPerBin)
{
    bins.push_back(peak);
    if (bins.size() < waveformPeakLimit)
        return;
    // Each pair covers two adjacent, equally long windows. Retain its
    // maximum, then make every subsequent bin cover this same duration.
    for (qsizetype i = 0; i < bins.size() / 2; ++i)
        bins[i] = std::max(bins[2 * i], bins[2 * i + 1]);
    bins.resize(bins.size() / 2);
    samplesPerBin *= 2;
}

inline QString waveformCacheFile(const QString &directory, int track)
{
    return QDir(directory).filePath(QStringLiteral("track-%1.f32").arg(track));
}

inline QVector<float> readWaveformPeaks(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    constexpr qsizetype maxBytes = waveformPeakLimit * sizeof(float);
    const QByteArray data = file.read(maxBytes + 1);
    if (data.isEmpty() || data.size() > maxBytes || data.size() % sizeof(float) != 0
            || file.error() != QFileDevice::NoError || !file.atEnd())
        return {};
    QVector<float> peaks(data.size() / sizeof(float));
    std::memcpy(peaks.data(), data.constData(), size_t(data.size()));
    for (float value : peaks)
        if (!std::isfinite(value) || value < 0.f || value > 1.f)
            return {};
    return peaks;
}

inline bool writeWaveformPeaks(const QString &path, const QVector<float> &peaks)
{
    QSaveFile file(path);
    const qint64 bytes = peaks.size() * sizeof(float);
    return file.open(QIODevice::WriteOnly)
        && file.write(reinterpret_cast<const char *>(peaks.constData()), bytes) == bytes
        && file.commit();
}
}
#endif
