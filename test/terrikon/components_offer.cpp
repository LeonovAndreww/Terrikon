// SPDX-License-Identifier: GPL-2.0-or-later
#include "terrikon/components.hpp"
#include "maininterface/compositor.hpp"
#include "terrikon/media_task_limit.hpp"
#include <QApplication>
#include <QElapsedTimer>
#include <QMessageBox>
#include <QLabel>
#include <QSettings>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>
#include <cassert>
extern "C" {
const char vlc_module_name[] = "terrikon-components-offer-test";
libvlc_int_t *libvlc_InternalCreate();
void libvlc_InternalDestroy(libvlc_int_t *);
}
namespace terrikon {
QString findTool(const QString &) { return {}; }
void keepPluginLoaded() {}
bool launchMediaTask(MediaTaskLane, std::function<void ()>) { assert(false); return false; }
MediaTaskStart tryLaunchMediaTask(MediaTaskLane, std::function<void ()>)
{ assert(false); return MediaTaskStart::Unavailable; }
QString mediaTasksBusyText() { return QStringLiteral("busy"); }
}
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    auto *vlc = libvlc_InternalCreate();
    assert(vlc);
    auto *intf = vlc_object_create<qt_intf_t>(vlc);
    assert(intf);
    const QString id = QStringLiteral("ffmpeg");
    const bool checkStatus = argc > 1;
    int prompts = 0;
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, [&] {
        if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
        {
            ++prompts;
            box->done(QMessageBox::No);
        }
    });
    timer.start(10);
    { terrikon::Components manager(intf); manager.offer(id, QStringLiteral("Clip")); }
    { terrikon::Components manager(intf); manager.offer(id, QStringLiteral("Clip")); }
    assert(prompts == 1);
    // The preference does not block an explicit retry. Synthetic curl
    // exits with an error, never reaching a network endpoint.
    {
        terrikon::Components manager(intf);
        int failures = 0;
        QObject::connect(&manager, &terrikon::Components::failed,
                         [&](const QString &failedId, const QString &) {
            assert(failedId == id);
            ++failures;
        });
        manager.showDialog();
        manager.install(id);
        QElapsedTimer elapsed; elapsed.start();
        while (manager.busy(id) && elapsed.elapsed() < 5000)
        {
            app.processEvents(); QThread::msleep(5);
        }
        assert(!manager.busy(id) && failures == 1);
        if (checkStatus)
        {
            const auto errorVisible = [] {
                for (auto *window : QApplication::topLevelWidgets())
                    if (window->isVisible())
                        for (auto *label : window->findChildren<QLabel *>())
                            if (label->text().contains(QStringLiteral("Could not download:")))
                                return true;
                return false;
            };
            assert(errorVisible());
            for (auto *window : QApplication::topLevelWidgets())
                if (window->isVisible()) window->close();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            manager.showDialog();
            assert(errorVisible());
        }
    }
    { terrikon::Components manager(intf); manager.offer(id, QStringLiteral("Clip")); }
    assert(prompts == 1);
    vlc_object_delete(intf);
    libvlc_InternalDestroy(vlc);
}
