/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "terrikon/components.hpp"
#include "terrikon/link_resolver.hpp"

#include <QCoreApplication>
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
    assert(argc == 3);
    const QString video = QString::fromLatin1(argv[1]);
    const bool passthrough = QByteArray(argv[2]) == "passthrough";
    const bool separateAudio = QByteArray(argv[2]) == "split";
    QTimer::singleShot(10000, &app, [&app] { app.exit(2); });
    terrikon::resolveLink(&app, QUrl(QStringLiteral("https://example.invalid/fixture")),
                         [&](const terrikon::ResolvedLink &link) {
        qInfo("%s", qPrintable(link.error.isEmpty() ? link.mrl : link.error));
        if (passthrough)
        {
            app.exit(!link.passthrough || !link.error.isEmpty() || !link.mrl.isEmpty()
                     || !link.title.isEmpty() || !link.options.isEmpty());
            return;
        }
        app.exit(link.passthrough || !link.error.isEmpty() || link.mrl != QStringLiteral("https://example.invalid/") + video
                 || link.options.contains(QStringLiteral(":input-slave=https://example.invalid/a"))
                        != separateAudio);
    });
    return app.exec();
}
