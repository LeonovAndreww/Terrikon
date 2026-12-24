#include "terrikon/lyrics_lrc.hpp"

#include <QBuffer>
#include <cassert>
#include <iostream>

using namespace terrikon;

static QByteArray entry(qint64 ms, const QByteArray &text)
{
    return QByteArray::number(ms) + '\x1f' + text + '\x1e';
}

int main()
{
    const auto latin = QStringLiteral("[00:03][00:01.50] hello\r\n[00:00.001]start\n[offset:500]");
    assert(parseLrc(latin) == entry(0, "start") + entry(1000, "hello") + entry(2500, "hello"));
    assert(parseLrc(QStringLiteral("[00:01:125] one\n[00:01.125]two")) == entry(1125, "one") + entry(1125, "two"));
    const qint64 untimed = -1;
    assert(parseLrc(QStringLiteral("\n[ar:artist]\nalpha\n\nbeta\n")) ==
           entry(untimed, "alpha") + entry(untimed, "") + entry(untimed, "beta"));
    const auto ru = QString::fromUtf8("Привет, мир!");
    assert(decodeLrc(ru.toUtf8()) == ru);
    assert(decodeLrc(QByteArray::fromHex("cff0e8e2e5f22c20ece8f021")) == ru);
    assert(decodeLrc(QByteArray::fromHex("efbbbf") + ru.toUtf8()) == ru);
    // A Unicode BOM is authoritative, before the UTF-8/CP1251 heuristic.
    for (const auto encoding : {QStringConverter::Utf16LE, QStringConverter::Utf16BE})
    {
        QStringEncoder encoder(encoding, QStringConverter::Flag::WriteBom);
        const QString timed = QStringLiteral("[00:01.25]") + ru + QStringLiteral(" 🌙");
        QByteArray encoded = encoder(timed);
        QBuffer utf16File(&encoded);
        assert(utf16File.open(QIODevice::ReadOnly));
        assert(readLrc(utf16File) == timed);
        assert(parseLrc(decodeLrc(encoded)) == entry(1250, (ru + QStringLiteral(" 🌙")).toUtf8()));
    }
    const auto replacement = QString(QChar(0xfffd));
    const auto brokenRussian = QByteArray("[00:01]") + ru.toUtf8() + char(0xff);
    assert(parseLrc(decodeLrc(brokenRussian)) == entry(1000, (ru + replacement).toUtf8()));
    assert(decodeLrc(QByteArray("ASCII") + char(0xff)) == QStringLiteral("ASCII") + replacement);
    assert(decodeLrc(QByteArray::fromHex("efbbbf") + QByteArray("text") + char(0xff))
           == QStringLiteral("text") + replacement);
    const auto other = QString::fromUtf8("日本語 – Ελληνικά – مرحبا");
    assert(decodeLrc(other.toUtf8()) == other);
    assert(decodeLrc(other.toUtf8() + char(0xff)) == other + replacement);
    assert(decodeLrc(QByteArray::fromHex("efbfbdff")) == replacement + replacement);
    assert(decodeLrc(QByteArray::fromHex("c4e0")) == QString::fromUtf8("Да"));
    assert(parseLrc(QStringLiteral("[00:01]") + ru) == entry(1000, ru.toUtf8()));
    assert(decodeLrc(QByteArray(LrcInputLimit, 'a')).size() == LrcInputLimit);
    assert(decodeLrc(QByteArray(LrcInputLimit + 1, 'a')).isEmpty());
    QByteArray bytes = "[00:01]line";
    QBuffer buffer(&bytes);
    assert(buffer.open(QIODevice::ReadOnly));
    assert(parseLrc(readLrc(buffer)) == entry(1000, "line"));
    assert(parseLrc(QStringLiteral("\n").repeated(LrcLineLimit - 1) + QStringLiteral("word")) == entry(untimed, "word"));
    assert(parseLrc(QStringLiteral("\n").repeated(LrcLineLimit) + QStringLiteral("word")).isEmpty());
    assert(parseLrc(QStringLiteral("[525600:00]last")) == entry(LrcTimeLimit, "last"));
    assert(parseLrc(QStringLiteral("[525600:01]too late")).isEmpty());
    assert(scaleLrc(QStringLiteral("[00:10.50]text"), 2) == QStringLiteral("[00:21.00]text"));
    assert(scaleLrc(QStringLiteral("[525600:00]text"), 2).isEmpty());
    const QString repeated = QStringLiteral("[00:01]").repeated(LrcEntryLimit);
    assert(!parseLrc(repeated + QStringLiteral("word")).isEmpty());
    assert(parseLrc(repeated + QStringLiteral("[00:01]word")).isEmpty());
    std::cout << "lyrics parser: PASS\n";
}
