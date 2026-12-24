/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "qt.hpp"
#include "maininterface/compositor.hpp"
#include "terrikon/video_preview.hpp"
#include "terrikon/media_task_limit.hpp"
#include <QGuiApplication>
#include <QCoreApplication>
#include <QEventLoop>
#include <QQuickWindow>
#include <QElapsedTimer>
#include <QThread>
#include <QUrl>
#include <cassert>
#include "../../lib/libvlc_internal.h"

bool terrikon::launchMediaTask(MediaTaskLane, std::function<void()>) { return false; }
MediaTaskStart terrikon::tryLaunchMediaTask(MediaTaskLane, std::function<void()>) { return MediaTaskStart::Unavailable; }

static void waitUntil(auto ready)
{
    QElapsedTimer clock;
    clock.start();
    while (!ready() && clock.elapsed() < 2500)
    {
        QCoreApplication::processEvents();
        QThread::msleep(10);
    }
    assert(ready());
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    assert(argc == 3);
    const char *options[] = {"--rawvid-fps=25:1", "--rawvid-aspect-ratio=1:1", "--rawvid-chroma=BGRA"};
    auto *vlc = libvlc_new(3, options);
    assert(vlc);
    auto *intf = vlc_object_create<qt_intf_t>(vlc->p_libvlc_int);
    assert(intf);

    QQuickWindow window;
    window.resize(160, 90);
    window.show();
    terrikon::VideoPreview::setInterface(intf);
    {
        terrikon::VideoPreview tile(window.contentItem());
        tile.setSize(QSizeF(160, 90));
        const auto red = QUrl::fromLocalFile(QString::fromLocal8Bit(argv[1]));
        const auto blue = QUrl::fromLocalFile(QString::fromLocal8Bit(argv[2]));
        tile.setSource(red);
        waitUntil([&] {
            const auto image = window.grabWindow();
            return tile.hasFrame() && !image.isNull() && image.pixelColor(80, 45).red() > 190;
        });

        // Inject a frame already queued by the old video output.
        assert(QMetaObject::invokeMethod(&tile, "frameReady", Qt::QueuedConnection, Q_ARG(quint64, 2)));
        tile.setSource({});
        QCoreApplication::sendPostedEvents(&tile, QEvent::MetaCall);
        assert(!tile.hasFrame());
        tile.setSource(blue);
        waitUntil([&] {
            const auto image = window.grabWindow();
            return tile.hasFrame() && !image.isNull() && image.pixelColor(80, 45).blue() > 190;
        });

        terrikon::VideoPreview::setHoverEnabled(false);
        assert(!tile.hasFrame());
        auto *backdrop = new terrikon::VideoPreview(window.contentItem());
        backdrop->setProperty("backdrop", true);
        backdrop->setSize(QSizeF(160, 90));
        backdrop->setSource(red);
        waitUntil([&] { return backdrop->hasFrame(); });
        tile.setSource(red); // No tile player when the setting is off.
        QCoreApplication::processEvents();
        assert(!tile.hasFrame());
        terrikon::VideoPreview::beginShutdown(intf);
        assert(!backdrop->hasFrame());
        delete backdrop;
    }
    terrikon::VideoPreview::shutdown(intf);
    vlc_object_delete(intf);
    libvlc_release(vlc);
    qInfo("Real VLC first red and blue frames, hover off/backdrop alive, and clean preview shutdown");
}
