/*****************************************************************************
 * smart_clip_h264.hpp: AVC access points and decoder configuration
 *****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *****************************************************************************/

#ifndef TERRIKON_SMART_CLIP_H264_HPP
#define TERRIKON_SMART_CLIP_H264_HPP

#include <QByteArray>
#include <QList>
#include <QtEndian>
#include <cstdint>
#include <optional>

namespace terrikon {

// AVC packets can be Annex B (e.g. MPEG-TS) or length-prefixed (MP4, MKV).
// The decoder configuration, not a guess based on the first bytes, tells
// which is in use. For Annex B, strip start codes and trailing_zero_8bits.
class AvcNals
{
public:
    AvcNals(QByteArrayView data, int lengthSize)
        : m_data(data), m_lengthSize(lengthSize) {}

    QByteArrayView next()
    {
        if (m_data.isEmpty() || !m_valid)
            return {};
        if (m_lengthSize)
        {
            if (m_lengthSize > m_data.size())
                return invalid();
            quint32 length = 0;
            for (int i = 0; i < m_lengthSize; ++i)
                length = (length << 8) | quint8(m_data[i]);
            m_data = m_data.sliced(m_lengthSize);
            if (!length || length > quint64(m_data.size()))
                return invalid();
            const auto nal = m_data.first(length);
            m_data = m_data.sliced(length);
            return nal;
        }

        const auto *begin = m_data.data();
        const auto *end = begin + m_data.size();
        const auto *start = startCode(begin, end);
        if (start == end)
            return invalid();
        const auto *payload = start + 3;
        const auto *nextStart = startCode(payload, end);
        const auto *tail = nextStart;
        while (tail > payload && tail[-1] == 0)
            --tail;
        m_data = QByteArrayView(nextStart, end - nextStart);
        return tail > payload ? QByteArrayView(payload, tail - payload) : invalid();
    }

    bool valid() const { return m_valid; }

private:
    static const char *startCode(const char *p, const char *end)
    {
        for (; end - p >= 3; ++p)
            if (p[0] == 0 && p[1] == 0 && p[2] == 1)
                return p;
        return end;
    }

    QByteArrayView invalid()
    {
        m_valid = false;
        return {};
    }

    QByteArrayView m_data;
    int m_lengthSize;
    bool m_valid = true;
};

inline int avcNalType(QByteArrayView nal) { return nal.isEmpty() ? 0 : nal[0] & 31; }

inline QByteArray avcRbsp(QByteArrayView escaped)
{
    QByteArray data;
    int zeros = 0;
    for (char b : escaped)
    {
        if (zeros >= 2 && b == 3)
        {
            zeros = 0;
            continue;
        }
        data.append(b);
        zeros = b == 0 ? zeros + 1 : 0;
    }
    return data;
}

inline int avcParameterId(QByteArrayView nal)
{
    const int header = avcNalType(nal) == 7 ? 4 : 1;
    if (nal.size() <= header)
        return -1;
    const QByteArray data = avcRbsp(nal.sliced(header));
    int zeros = 0;
    auto bit = [&](int i) { return (quint8(data[i / 8]) >> (7 - i % 8)) & 1; };
    while (zeros < 9 && zeros < data.size() * 8 && !bit(zeros))
        ++zeros;
    if (zeros == 9 || 2 * zeros + 1 > data.size() * 8)
        return -1;
    int value = 1;
    for (int i = zeros + 1; i <= 2 * zeros; ++i)
        value = value * 2 + bit(i);
    return value - 1;
}

enum class AvcAccess { None, Idr, Recovery };

inline bool avcImmediateRecovery(QByteArrayView nal)
{
    const QByteArray data = avcRbsp(nal.sliced(1));
    qsizetype offset = 0;
    auto field = [&] {
        qsizetype value = 0;
        while (offset < data.size())
        {
            const quint8 part = quint8(data[offset++]);
            value += part;
            if (part != 255)
                return value;
        }
        return qsizetype(-1);
    };
    while (offset < data.size())
    {
        const auto type = field();
        const auto length = field();
        if (length < 0 || length > data.size() - offset)
            return false;
        // recovery_frame_cnt == 0 (ue(v) = 1) and exact_match_flag == 1.
        if (type == 6 && length > 0 && (quint8(data[offset]) & 0xc0) == 0xc0)
            return true;
        offset += length;
    }
    return false;
}

inline AvcAccess avcAccessPoint(QByteArrayView data, int lengthSize)
{
    AvcNals nals(data, lengthSize);
    bool recovery = false;
    for (auto nal = nals.next(); !nal.isEmpty(); nal = nals.next())
    {
        if (avcNalType(nal) == 5)
            return AvcAccess::Idr;
        if (avcNalType(nal) == 6)
            recovery |= avcImmediateRecovery(nal);
    }
    return nals.valid() && recovery ? AvcAccess::Recovery : AvcAccess::None;
}

class AvcConfiguration
{
public:
    bool read(QByteArrayView data)
    {
        if (data.size() >= 7 && data[0] == 1)
        {
            m_fields = data.first(4).toByteArray();
            m_lengthSize = (quint8(data[4]) & 3) + 1;
            const int spsCount = quint8(data[5]) & 31;
            data = data.sliced(6);
            if (!readSets(data, spsCount, m_sps) || data.empty())
                return false;
            const int ppsCount = quint8(data[0]);
            data = data.sliced(1);
            if (!readSets(data, ppsCount, m_pps))
                return false;
            // High-profile extension: chroma format, two bit depths, and
            // possibly SPS extensions. The latter are outside our AVC subset.
            if (!data.empty() && (data.size() != 4 || data[3] != 0))
                return false;
            m_extension = data.toByteArray();
        }
        else
        {
            AvcNals nals(data, 0);
            for (auto nal = nals.next(); !nal.isEmpty(); nal = nals.next())
            {
                if (avcNalType(nal) == 7)
                    m_sps.append(nal.toByteArray());
                if (avcNalType(nal) == 8)
                    m_pps.append(nal.toByteArray());
            }
            if (!nals.valid() || m_sps.empty() || m_sps.front().size() < 4)
                return false;
            m_fields = QByteArray(1, 1) + m_sps.front().mid(1, 3);
        }
        return !m_sps.empty() && !m_pps.empty()
            && validIds(m_sps, 7, 31) && validIds(m_pps, 8, 255);
    }

    int lengthSize() const { return m_lengthSize; }
    int profileIdc() const { return quint8(m_fields[1]); }

    QByteArrayView parameterSet(int type, int id) const
    {
        const auto &sets = type == 7 ? m_sps : m_pps;
        for (const auto &set : sets)
            if (avcParameterId(set) == id)
                return set;
        return {};
    }

    bool hasSet(QByteArrayView nal) const
    {
        const auto &sets = avcNalType(nal) == 7 ? m_sps : m_pps;
        for (const auto &set : sets)
            if (QByteArrayView(set) == nal)
                return true;
        return false;
    }

    int availableId() const
    {
        // x264 assigns the same ID to its SPS and PPS. Both must be free.
        for (int id = 0; id < 32; ++id)
            if (!hasId(m_sps, id) && !hasId(m_pps, id))
                return id;
        return -1;
    }

    bool merge(const AvcConfiguration &edge)
    {
        if (m_fields[1] != edge.m_fields[1] || m_fields[3] != edge.m_fields[3]
                || m_sps.size() + edge.m_sps.size() > 31
                || m_pps.size() + edge.m_pps.size() > 255)
            return false;
        for (const auto &set : edge.m_sps)
            if (hasId(m_sps, avcParameterId(set)))
                return false;
        for (const auto &set : edge.m_pps)
            if (hasId(m_pps, avcParameterId(set)))
                return false;

        // Only advertise profile compatibility flags common to both.
        m_fields[2] = char(m_fields[2] & edge.m_fields[2]);
        if (m_extension.isEmpty())
            m_extension = edge.m_extension;
        else if (!edge.m_extension.isEmpty() && m_extension != edge.m_extension)
            return false;
        m_sps.append(edge.m_sps);
        m_pps.append(edge.m_pps);
        return true;
    }

    QByteArray record() const
    {
        QByteArray result = m_fields;
        result.append(char(0xff)); // all output access units have 4-byte lengths
        result.append(char(0xe0 | m_sps.size()));
        appendSets(result, m_sps);
        result.append(char(m_pps.size()));
        appendSets(result, m_pps);
        result.append(m_extension);
        return result;
    }

private:
    static bool validIds(const QList<QByteArray> &sets, int type, int maximum)
    {
        for (const auto &set : sets)
        {
            const int id = avcParameterId(set);
            if (avcNalType(set) != type || id < 0 || id > maximum || set.size() > 65535)
                return false;
        }
        return true;
    }

    static bool hasId(const QList<QByteArray> &sets, int id)
    {
        for (const auto &set : sets)
            if (avcParameterId(set) == id)
                return true;
        return false;
    }

    static bool readSets(QByteArrayView &data, int count, QList<QByteArray> &sets)
    {
        for (int i = 0; i < count; ++i)
        {
            if (data.size() < 2)
                return false;
            const int length = qFromBigEndian<quint16>(data.data());
            data = data.sliced(2);
            if (!length || length > data.size())
                return false;
            sets.append(data.first(length).toByteArray());
            data = data.sliced(length);
        }
        return true;
    }

    static void appendSets(QByteArray &result, const QList<QByteArray> &sets)
    {
        for (const auto &set : sets)
        {
            char length[2];
            qToBigEndian<quint16>(set.size(), length);
            result.append(length, sizeof(length));
            result.append(set);
        }
    }

    QByteArray m_fields;
    QByteArray m_extension;
    QList<QByteArray> m_sps;
    QList<QByteArray> m_pps;
    int m_lengthSize = 0;
};

// Return a length-prefixed AU with a decoder refresh, or an empty array if
// this recovery picture cannot be used as the first sample of a splice.
QByteArray avcRefresh(QByteArrayView payload, const AvcConfiguration &avc);
bool avcPrunePriorReferences(QByteArrayView payload, const AvcConfiguration &avc,
                             std::optional<unsigned> &previous, QByteArray &rewritten);

}

#endif
