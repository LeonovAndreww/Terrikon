/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "terrikon/components.hpp"
#include "terrikon/link_resolver.hpp"
#include "terrikon/queue_selection.hpp"
#ifdef WITH_CURRENT
# include "terrikon/gui_media_process.hpp"
#endif
#include <QCoreApplication>
#include <QFile>
#include <QEventLoop>
#include <QTemporaryDir>
#include <QTimer>
#include <cassert>
namespace terrikon {
QString findTool(const QString &) { return qEnvironmentVariable("TERRIKON_YTDLP_WRAPPER"); }
Components *Components::instance() { return nullptr; }
void Components::offer(const QString &, const QString &) {}
}
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    const auto log = dir.filePath("events");
    qputenv("QUEUE_LOG", log.toUtf8());
    int done = 0;
    terrikon::PlaylistPlayIntent intent;
    for (int i = 0; i < 6; ++i)
    {
        const QUrl url(QStringLiteral("https://example.invalid/fixture%1").arg(i));
        auto callback = [&](const terrikon::ResolvedLink &link) {
            assert(link.error.isEmpty());
            if (++done ==
#ifdef WITH_CURRENT
                5
#else
                6
#endif
            )
                app.quit();
        };
#ifdef WITH_CURRENT
        const auto token = intent.begin(i == 2);
        terrikon::resolveLink(&app, url, callback, [&, token] {
            return token.replacesQueue ? intent.accepts(token) : intent.acceptsAppend(token);
        });
#else
        terrikon::resolveLink(&app, url, callback);
#endif
    }
    intent.begin(); // supersede autoplay without discarding ordinary append requests
    QTimer::singleShot(10000, &app, [&] { app.exit(2); });
    if (app.exec())
        return 2;
    QFile events(log);
    assert(events.open(QIODevice::ReadOnly));
    int active = 0, peak = 0;
    QList<int> starts;
    for (const auto &line : events.readAll().trimmed().split('\n'))
    {
        if (line.startsWith("start "))
        {
            starts << line.mid(6).toInt();
            peak = qMax(peak, ++active);
        }
        else
            --active;
    }
    qInfo("maximum active children: %d", peak);
    assert(active == 0);
#ifdef WITH_CURRENT
    assert(starts.size() == 5 && !starts.contains(2));

    // A GUI interface can unload while QApp remains alive. Stop all active
    // helpers using the shared deadline, discard pending old requests,
    // and then reopen a fresh resolver queue in the same application.
    events.close();
    int oldReplies = 0;
    for (int i = 6; i < 10; ++i)
        terrikon::resolveLink(&app, QUrl(QStringLiteral("https://example.invalid/fixture%1").arg(i)),
                              [&](const terrikon::ResolvedLink &) { ++oldReplies; });
    QEventLoop settle;
    QTimer::singleShot(50, &settle, &QEventLoop::quit);
    settle.exec();
    terrikon::GuiMediaProcess::shutdownAll();
    terrikon::shutdownLinkResolver();
    assert(oldReplies == 0);

    int newReplies = 0;
    QEventLoop reopened;
    terrikon::resolveLink(&app, QUrl(QStringLiteral("https://example.invalid/fixture5")),
                          [&](const terrikon::ResolvedLink &link) {
        assert(link.error.isEmpty());
        ++newReplies;
        reopened.quit();
    });
    QTimer::singleShot(3000, &reopened, &QEventLoop::quit);
    reopened.exec();
    assert(newReplies == 1 && oldReplies == 0);
    terrikon::GuiMediaProcess::shutdownAll();
    terrikon::shutdownLinkResolver();
#endif
    return peak > 2;
}
