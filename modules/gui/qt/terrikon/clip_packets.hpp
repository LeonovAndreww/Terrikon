/*****************************************************************************
 * clip_packets.hpp: bounded packet accounting for clip estimates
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

#ifndef TERRIKON_CLIP_PACKETS_HPP
#define TERRIKON_CLIP_PACKETS_HPP

#include <QByteArray>
#include <QList>
#include <QMap>
#include <cmath>

namespace terrikon {

/* ffprobe writes packet records first and the complete stream list last.
 * Keep just a sum per stream (not every packet in a long OBS recording).
 * The complete stream list is what defines ffmpeg's 0:a:N ordering. */
class ClipPackets
{
public:
    explicit ClipPackets(double end) : m_end(end) {}

    void add(const QByteArray &chunk)
    {
        if (m_failed)
            return;
        qsizetype begin = 0;
        while (begin < chunk.size())
        {
            const qsizetype newline = chunk.indexOf('\n', begin);
            const qsizetype length = (newline < 0 ? chunk.size() : newline) - begin;
            if (length > 4096 - m_line.size())
            {
                m_failed = true;
                m_line.clear();
                return;
            }
            m_line.append(chunk.constData() + begin, length);
            if (newline < 0)
                return;
            record(m_line.trimmed());
            m_line.clear();
            if (m_failed)
                return;
            begin = newline + 1;
        }
    }

    double bytes(const QList<int> &keptAudio, int copiedAudio)
    {
        if (!m_line.isEmpty())
        {
            record(m_line.trimmed());
            m_line.clear();
        }
        if (m_failed || m_streams.isEmpty())
            return -1.;
        double sum = 0.;
        int audioRank = 0;
        bool haveVideo = false;
        for (auto it = m_streams.cbegin(); it != m_streams.cend(); ++it)
        {
            if (it->type == Audio)
            {
                if (copiedAudio < 0 || keptAudio.contains(audioRank))
                    sum += m_bytes.value(it.key());
                ++audioRank;
            }
            else if (it->type == Video && !haveVideo)
            {
                sum += m_bytes.value(it.key());
                haveVideo = true;
            }
        }
        return sum;
    }

    QList<int> audioChannels() const
    {
        QList<int> channels;
        for (const Stream &stream : m_streams)
            if (stream.type == Audio)
                channels << stream.channels;
        return channels;
    }

private:
    enum StreamType { Other, Audio, Video };
    struct Stream { StreamType type; int channels; };

    void record(const QByteArray &line)
    {
        const auto fields = line.split('|');
        const bool packet = fields.value(0) == "packet";
        if (!packet && fields.value(0) != "stream")
            return;
        int index = -1, channels = 0;
        double pts = 0.;
        bool dated = false, attached = false;
        qint64 bytes = 0;
        StreamType type = Other;
        for (const QByteArray &field : fields)
        {
            const auto eq = field.indexOf('=');
            if (eq <= 0)
                continue;
            const auto key = field.left(eq), value = field.mid(eq + 1);
            if (key == "index" || key == "stream_index")
            {
                bool ok = false;
                const int parsed = value.toInt(&ok);
                if (ok)
                    index = parsed;
            }
            else if (key == "codec_type")
                type = value == "audio" ? Audio : value == "video" ? Video : Other;
            else if (key == "pts_time")
                pts = value.toDouble(&dated);
            else if (key == "channels")
                channels = value.toInt();
            else if (key == "size")
                bytes = value.toLongLong();
            else if (key == "disposition:attached_pic")
                attached = value == "1";
        }
        if (index < 0)
            return;
        if (!packet)
        {
            if (m_streams.size() >= 4096 && !m_streams.contains(index))
                m_failed = true;
            else
                m_streams.insert(index, { attached ? Other : type, channels });
        }
        else if (type != Other && dated && std::isfinite(pts) && pts <= m_end && bytes > 0)
        {
            if (m_bytes.size() >= 4096 && !m_bytes.contains(index))
                m_failed = true;
            else
                m_bytes[index] += double(bytes);
        }
    }

    const double m_end;
    QByteArray m_line;
    QMap<int, Stream> m_streams;
    QMap<int, double> m_bytes;
    bool m_failed = false;
};
}

#endif
