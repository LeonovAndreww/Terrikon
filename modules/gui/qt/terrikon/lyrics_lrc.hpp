/* Bounded LRC parsing and legacy text decoding. */
#ifndef TERRIKON_LYRICS_LRC_HPP
#define TERRIKON_LYRICS_LRC_HPP

#include <QByteArray>
#include <QIODevice>
#include <QRegularExpression>
#include <QStringConverter>
#include <QStringView>

#include <algorithm>
#include <cmath>
#include <map>

namespace terrikon {

inline constexpr qsizetype LrcInputLimit = 2 * 1024 * 1024;
inline constexpr qsizetype LrcLineLimit = 20000;
inline constexpr qsizetype LrcEntryLimit = 20000;
inline constexpr qsizetype LrcOutputLimit = 4 * 1024 * 1024;
inline constexpr qint64 LrcTimeLimit = 365LL * 24 * 60 * 60 * 1000;

inline QString decodeLrc(const QByteArray &bytes)
{
    if (bytes.size() > LrcInputLimit)
        return {};
    // Honor UTF-16 BOMs both ways before the legacy UTF-8/CP1251
    // heuristic. Otherwise the timestamp's embedded NULs prevent parsing.
    if (bytes.startsWith("\xff\xfe") || bytes.startsWith("\xfe\xff"))
    {
        QStringDecoder utf16(QStringConverter::Utf16, QStringConverter::Flag::Stateless);
        return utf16(bytes);
    }
    QStringDecoder utf8(QStringConverter::Utf8, QStringConverter::Flag::Stateless);
    QString text = utf8(bytes);
    if (!utf8.hasError() || bytes.startsWith("\xef\xbb\xbf"))
        return text;

    // A few CP1251 byte pairs can also be valid UTF-8. Count evidence
    // rather than treating one intact sequence as conclusive. ASCII is
    // common to both encodings and supplies no evidence.
    qsizetype validSequences = 0, replacements = 0;
    for (QChar c : text)
    {
        if (c.unicode() == 0xfffd)
            ++replacements;
        else if (c.unicode() > 0x7f && !c.isLowSurrogate())
            ++validSequences;
    }
    // An encoded U+FFFD is itself one valid UTF-8 sequence, not an error.
    const auto literalReplacements = std::min(replacements, bytes.count("\xef\xbf\xbd"));
    validSequences += literalReplacements;
    const auto errors = replacements - literalReplacements;
    // A tie (or more intact sequences) is ambiguous: prefer UTF-8.
    if (errors <= validSequences)
        return text;

    // Windows-1251 is not among the built-in Qt 6 codecs.
    static constexpr ushort cp1251[] = {
        0x0402, 0x0403, 0x201a, 0x0453, 0x201e, 0x2026, 0x2020, 0x2021,
        0x20ac, 0x2030, 0x0409, 0x2039, 0x040a, 0x040c, 0x040b, 0x040f,
        0x0452, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014,
        0xfffd, 0x2122, 0x0459, 0x203a, 0x045a, 0x045c, 0x045b, 0x045f,
        0x00a0, 0x040e, 0x045e, 0x0408, 0x00a4, 0x0490, 0x00a6, 0x00a7,
        0x0401, 0x00a9, 0x0404, 0x00ab, 0x00ac, 0x00ad, 0x00ae, 0x0407,
        0x00b0, 0x00b1, 0x0406, 0x0456, 0x0491, 0x00b5, 0x00b6, 0x00b7,
        0x0451, 0x2116, 0x0454, 0x00bb, 0x0458, 0x0405, 0x0455, 0x0457,
    };
    const auto legacyCharacter = [](unsigned char c) -> QChar {
        return QChar(c < 0x80 ? c : c < 0xc0 ? cp1251[c - 0x80] : 0x0410 + c - 0xc0);
    };
    // Without encoding metadata the decision can be ambiguous. Use the
    // legacy codec only when several high bytes actually look Cyrillic,
    // not for a lone corrupt byte in otherwise ASCII text.
    qsizetype high = 0, cyrillic = 0;
    for (unsigned char c : bytes)
        if (c >= 0x80)
        {
            ++high;
            const auto unicode = legacyCharacter(c).unicode();
            if (unicode >= 0x0400 && unicode <= 0x04ff)
                ++cyrillic;
        }
    if (cyrillic < 2 || cyrillic * 2 < high)
        return text;

    text.clear();
    text.reserve(bytes.size());
    for (unsigned char c : bytes)
        text.append(legacyCharacter(c));
    return text;
}

inline QString readLrc(QIODevice &file)
{
    // Bound the actual read, even if the file grows after it is opened.
    return decodeLrc(file.read(LrcInputLimit + 1));
}

// LRCLIB versions played at another speed use the same timestamp bounds.
inline QString scaleLrc(const QString &lrc, double factor)
{
    if (lrc.size() > LrcInputLimit || !std::isfinite(factor) || factor <= 0)
        return {};
    static const QRegularExpression stamp(QStringLiteral("\\[(\\d+):(\\d+(?:[.:]\\d+)?)\\]"));
    QString out;
    qsizetype from = 0, entries = 0;
    for (auto it = stamp.globalMatch(lrc); it.hasNext();)
    {
        const auto m = it.next();
        bool minutesOk, secondsOk;
        const qint64 minutes = m.captured(1).toLongLong(&minutesOk);
        const double seconds = m.captured(2).replace(QLatin1Char(':'), QLatin1Char('.')).toDouble(&secondsOk);
        if (!minutesOk || !secondsOk || minutes > LrcTimeLimit / 60000
            || !std::isfinite(seconds) || seconds > LrcTimeLimit / 1000 || ++entries > LrcEntryLimit)
            return {};
        const double scaled = (minutes * 60 + seconds) * factor;
        if (!std::isfinite(scaled) || scaled > LrcTimeLimit / 1000)
            return {};
        const long long cs = std::llround(scaled * 100);
        out += QStringView(lrc).sliced(from, m.capturedStart() - from);
        out += QString::asprintf("[%02lld:%02lld.%02lld]", cs / 6000, (cs / 100) % 60, cs % 100);
        if (out.size() > LrcInputLimit)
            return {};
        from = m.capturedEnd();
    }
    if (lrc.size() - from > LrcInputLimit - out.size())
        return {};
    out += QStringView(lrc).sliced(from);
    return out;
}

inline QByteArray parseLrc(const QString &lrc)
{
    if (lrc.size() > LrcInputLimit)
        return {};
    static const QRegularExpression stamp(QStringLiteral("^\\[(\\d+):(\\d+(?:[.:]\\d+)?)\\]$"));
    static const QRegularExpression offsetTag(QStringLiteral("^\\[offset:\\s*([+-]?\\d+)\\]"),
                                              QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression tag(QStringLiteral("^\\[[a-zA-Z#]+:.*\\]$"));
    std::multimap<qint64, QByteArray> timed;
    QList<QByteArray> plain;
    qsizetype entries = 0, expanded = 0, plainBytes = 0, lines = 0;
    qint64 offset = 0;
    // Keep a cursor in the original line; never copy the shrinking suffix.
    for (qsizetype start = 0; start <= lrc.size();)
    {
        if (++lines > LrcLineLimit)
            return {};
        const qsizetype end = lrc.indexOf(QLatin1Char('\n'), start);
        const QString line = QStringView(lrc).sliced(start, (end < 0 ? lrc.size() : end) - start).trimmed().toString();
        start = end < 0 ? lrc.size() + 1 : end + 1;
        if (const auto m = offsetTag.match(line); m.hasMatch())
        {
            bool ok;
            const qint64 value = m.captured(1).toLongLong(&ok);
            if (!ok || value < -LrcTimeLimit || value > LrcTimeLimit)
                return {};
            offset = value;
            continue;
        }
        QList<qint64> times;
        qsizetype pos = 0;
        while (pos < line.size() && line[pos] == QLatin1Char('['))
        {
            const qsizetype close = line.indexOf(QLatin1Char(']'), pos + 1);
            if (close < 0)
                break;
            if (close - pos > 64)
                break;
            const auto m = stamp.match(line.mid(pos, close - pos + 1));
            if (!m.hasMatch())
                break;
            bool minutesOk, secondsOk;
            const qint64 minutes = m.captured(1).toLongLong(&minutesOk);
            const double seconds = m.captured(2).replace(QLatin1Char(':'), QLatin1Char('.')).toDouble(&secondsOk);
            if (!minutesOk || !secondsOk || !std::isfinite(seconds)
                || minutes > LrcTimeLimit / 60000 || seconds > LrcTimeLimit / 1000)
                return {};
            const qint64 time = minutes * 60000 + std::llround(seconds * 1000);
            if (time > LrcTimeLimit || ++entries > LrcEntryLimit)
                return {};
            times.append(time);
            pos = close + 1;
        }
        if (!times.isEmpty())
        {
            const QByteArray text = QStringView(line).sliced(pos).trimmed().toUtf8();
            // Include an upper bound for the serialized timestamp and separators.
            const qsizetype entrySize = text.size() + 22;
            if (times.size() > (LrcOutputLimit - expanded) / entrySize)
                return {};
            expanded += times.size() * entrySize;
            for (qint64 t : times)
                timed.emplace(t, text);
        }
        else if (!tag.match(line).hasMatch())
        {
            const QByteArray text = line.toUtf8();
            if (text.size() + 22 > LrcOutputLimit - plainBytes)
                return {};
            plainBytes += text.size() + 22;
            plain.append(text);
        }
    }

    QByteArray raw;
    const auto add = [&raw](qint64 ms, const QByteArray &text) {
        raw += QByteArray::number(ms) + '\x1F' + text + '\x1E';
    };
    if (!timed.empty())
    {
        raw.reserve(expanded);
        for (const auto &[ms, text] : timed)
            add(std::max<qint64>(0, ms - offset), text);
    }
    else
    {
        qsizetype first = 0, last = plain.size();
        while (first < last && plain[first].isEmpty())
            ++first;
        while (first < last && plain[last - 1].isEmpty())
            --last;
        raw.reserve(plainBytes);
        // A plain lyric has no timestamp.
        for (; first < last; ++first)
            add(-1, plain[first]);
    }
    return raw;
}

} // namespace terrikon
#endif
