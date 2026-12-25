/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "terrikon/components.hpp"
#include "terrikon/link_resolver.hpp"

#include <QCoreApplication>
#include <QTimer>

#include <cassert>

namespace terrikon {
QString findTool(const QString &)
{
    return qEnvironmentVariable("TERRIKON_RESOLUTION_CASE") == "missing-tool"
        ? QString() : qEnvironmentVariable("TERRIKON_YTDLP_WRAPPER");
}
Components *Components::instance() { return nullptr; }
void Components::offer(const QString &, const QString &) {}
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    assert(argc == 3);
    assert(!terrikon::isWebPage(QUrl(QStringLiteral("https://example.invalid/channels.m3u?test=1"))));
    assert(!terrikon::isWebPage(QUrl(QStringLiteral("https://example.invalid/live.m3u8"))));
    assert(!terrikon::isWebPage(QUrl(QStringLiteral("http/ts://example.invalid/live"))));
    assert(!terrikon::isWebPage(QUrl(QStringLiteral("https/ts://example.invalid/live"))));
    assert(!terrikon::isWebPage(QUrl(QStringLiteral("udp/ts://@:1234"))));
    assert(!terrikon::isWebPage(QUrl(QStringLiteral("rtsp://example.invalid/live"))));
    assert(!terrikon::isWebPage(QUrl(QStringLiteral("https://example.invalid/video.ts?token=fixture"))));
    assert(terrikon::isWebPage(QUrl(QStringLiteral("https://example.invalid/fixture"))));
    const QString video = QString::fromLatin1(argv[1]);
    const bool passthrough = QByteArray(argv[2]) == "passthrough";
    const bool separateAudio = QByteArray(argv[2]) == "split";
    QTimer::singleShot(10000, &app, [&app] { app.exit(2); });
    const QUrl source(qEnvironmentVariable("TERRIKON_RESOLUTION_CASE") == "stdin-credentials"
        ? QStringLiteral("https://fixture-user:fixture-password@example.invalid/fixture?token=fixture-token")
        : qEnvironmentVariable("TERRIKON_RESOLUTION_ADDRESS", QStringLiteral("https://example.invalid/fixture")));
    terrikon::resolveLink(&app, source,
                         [&](const terrikon::ResolvedLink &link) {
        qInfo("%s", qPrintable(link.error.isEmpty() ? link.mrl : link.error));
        if (QByteArray(argv[2]) == "lazy-real")
        {
            if (!link.error.isEmpty() || link.playlist.size() != 30)
                return app.exit(1);
            for (qsizetype i = 0; i < link.playlist.size(); ++i)
            {
                const auto encoded = link.playlist[i].mrl.toLatin1();
                const QString expected = source.resolved(QUrl(QStringLiteral("/entry%1.wav").arg(i))).toString();
                if (!encoded.startsWith("ytdl://page/")
                    || QUrl::fromPercentEncoding(encoded.mid(12)) != expected)
                    return app.exit(1);
            }
            return app.exit(0);
        }
        if (QByteArray(argv[2]) == "lazy30")
        {
            if (!link.error.isEmpty() || link.playlist.size() != 29 || link.skippedPlaylistEntries != 1)
                return app.exit(1);
            int index = 0;
            for (const auto &entry : link.playlist)
            {
                if (index == 4)
                    ++index;
                const QString expected = QStringLiteral("https://www.youtube.com/watch?v=video%1")
                    .arg(index, 6, 10, QLatin1Char('0'));
                const auto encoded = entry.mrl.toLatin1();
                if (!encoded.startsWith("ytdl://page/")
                    || QUrl::fromPercentEncoding(encoded.mid(12)) != expected
                    || QUrl(entry.mrl).toEncoded() != encoded
                    || entry.title != QStringLiteral("Item %1").arg(index))
                    return app.exit(1);
                ++index;
            }
            return app.exit(0);
        }
        if (QByteArray(argv[2]) == "missing-tool")
        {
            app.exit(!link.toolMissing || link.error.isEmpty());
            return;
        }
        if (QByteArray(argv[2]) == "extractor-error")
        {
            app.exit(link.error.isEmpty() || link.error.contains(QStringLiteral("example.invalid"))
                     || link.error.contains(QStringLiteral("sample=1")));
            return;
        }
        if (QByteArray(argv[2]) == "playlist")
        {
#ifdef WITH_PLAYLIST
            app.exit(!link.error.isEmpty() || link.playlist.size() != 2
                || link.playlist[0].mrl != QStringLiteral("https://example.invalid/one")
                || link.playlist[1].mrl != QStringLiteral("https://example.invalid/two"));
#else
            app.exit(1);
#endif
            return;
        }
        if (QByteArray(argv[2]) == "partial-one" || QByteArray(argv[2]) == "partial-two")
        {
#ifdef WITH_PARTIAL_PLAYLIST
            const int count = QByteArray(argv[2]) == "partial-one" ? 1 : 2;
            app.exit(!link.error.isEmpty() || link.playlist.size() != count
                || link.skippedPlaylistEntries != 1
                || link.playlist[0].mrl != QStringLiteral("https://example.invalid/one")
                || (count == 2 && link.playlist[1].mrl != QStringLiteral("https://example.invalid/two")));
#else
            app.exit(1);
#endif
            return;
        }
        if (QByteArray(argv[2]) == "playlist-failed")
        {
            app.exit(link.error.isEmpty() || !link.playlist.isEmpty());
            return;
        }
        if (passthrough)
        {
            app.exit(!link.passthrough || !link.error.isEmpty() || !link.mrl.isEmpty()
                     || !link.title.isEmpty() || !link.options.isEmpty());
            return;
        }
        const auto fixture = qEnvironmentVariable("TERRIKON_RESOLUTION_CASE");
        const bool embedded = fixture == "generic-embedded" || fixture == "generic-hls" || fixture == "generic-query";
        app.exit((embedded && !link.options.contains(QStringLiteral(":http-user-agent=fixture")))
                 || link.passthrough || !link.error.isEmpty() || link.mrl != QStringLiteral("https://example.invalid/") + video
                 || link.options.contains(QStringLiteral(":input-slave=https://example.invalid/a"))
                        != separateAudio);
#ifdef WITH_LAZY_PLAYLIST
    }, {}, qEnvironmentVariable("TERRIKON_RESOLUTION_CASE").startsWith(QLatin1String("lazy")));
#else
    });
#endif
    return app.exec();
}
