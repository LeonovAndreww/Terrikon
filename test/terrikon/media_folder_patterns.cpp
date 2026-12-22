/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "terrikon/media_folder_patterns.hpp"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cassert>

int main()
{
    const QStringList videos{
        QStringLiteral("One.MPG"), QStringLiteral("one.mpg"), QStringLiteral("two.mpeg"),
        QStringLiteral("rip.m2ts"), QStringLiteral("cam.mts"), QStringLiteral("phone.3gp"),
        QStringLiteral("chapter.vob"), QStringLiteral("trailer.ogv"), QStringLiteral("game.mp4"),
    };
    const QStringList audio{
        QStringLiteral("score.aiff"), QStringLiteral("tape.ape"), QStringLiteral("studio.wv"),
        QStringLiteral("surround.mka"), QStringLiteral("movie.ac3"), QStringLiteral("radio.ogg"),
        QStringLiteral("demo.mp3"),
    };
    const QStringList unrelated{
        QStringLiteral("watchlist.m3u"), QStringLiteral("watchlist.xspf"), QStringLiteral("disc.iso"),
        QStringLiteral("firmware.bin"), QStringLiteral("files.zip"), QStringLiteral("subtitles.srt"),
        QStringLiteral("track.cue"),
    };
    QTemporaryDir fixture;
    assert(fixture.isValid());
    for (const auto &filename : videos + audio + unrelated)
    {
        QFile file(fixture.filePath(filename));
        assert(file.open(QIODevice::WriteOnly));
    }
    const QDir dir(fixture.path());
    assert(dir.mkdir(QStringLiteral("folder.mpg")));
    const auto verify = [&](const QStringList &patterns, const QStringList &expected) {
        const auto found = dir.entryList(patterns, QDir::Files | QDir::Readable);
        for (const auto &filename : expected)
            assert(found.contains(filename, Qt::CaseSensitive));
        assert(found.size() == expected.size());
    };
    verify(terrikon::videoPatterns(), videos);
    verify(terrikon::audioPatterns(), audio);
    return 0;
}
