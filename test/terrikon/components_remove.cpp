// SPDX-License-Identifier: GPL-2.0-or-later
#include "terrikon/components.hpp"
#include "maininterface/compositor.hpp"
#include "terrikon/media_task_limit.hpp"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QLockFile>
#include <QStandardPaths>
#include <QThread>

#include <cassert>

extern "C" {
const char vlc_module_name[] = "terrikon-components-remove-test";
libvlc_int_t *libvlc_InternalCreate();
void libvlc_InternalDestroy(libvlc_int_t *);
}
namespace terrikon {
QString findTool(const QString &name)
{
    const QString path = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
                       + QStringLiteral("/terrikon/tools/") + name;
    return QFile::exists(path) ? path : QString();
}
}

static void put(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    assert(file.open(QIODevice::WriteOnly));
    assert(file.write(bytes) == bytes.size());
    file.close();
    assert(file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
}

static QByteArray get(const QString &path)
{
    QFile file(path);
    assert(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    const QDir tools(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
                    + QStringLiteral("/terrikon/tools"));
    assert(QDir().mkpath(tools.path()));
    const auto ffmpeg = tools.filePath(QStringLiteral("ffmpeg"));
    const auto ffprobe = tools.filePath(QStringLiteral("ffprobe"));
    const QByteArray first("#!/bin/sh\necho 'ffmpeg version 8.0-fixture'\n"), second("fixture ffprobe");
    put(ffmpeg, first);
    put(ffprobe, second);
    auto *vlc = libvlc_InternalCreate();
    assert(vlc);
    auto *intf = vlc_object_create<qt_intf_t>(vlc);
    assert(intf);
    const QString id = QStringLiteral("ffmpeg");
    {
        terrikon::Components manager(intf);
        int failures = 0;
        QObject::connect(&manager, &terrikon::Components::failed, &app,
                         [&](const QString &component, const QString &error) {
            assert(component == id && !error.isEmpty());
            ++failures;
        });
        manager.showDialog();
        QElapsedTimer timer; timer.start();
        while (manager.version(id) != QStringLiteral("8.0") && timer.elapsed() < 3000)
        {
            app.processEvents(); QThread::msleep(5);
        }
        assert(manager.version(id) == QStringLiteral("8.0"));

        QLockFile lock(tools.filePath(id + QStringLiteral(".lock")));
        lock.setStaleLockTime(0);
        assert(lock.tryLock(0));
        manager.remove(id);
        assert(failures == 1 && get(ffmpeg) == first && get(ffprobe) == second);
        assert(manager.version(id) == QStringLiteral("8.0"));
        lock.unlock();

        const auto errorVisible = [] {
            for (auto *window : QApplication::topLevelWidgets())
                if (window->isVisible())
                    for (auto *label : window->findChildren<QLabel *>())
                        if (label->text().contains(QStringLiteral("Could not remove:")))
                            return true;
            return false;
        };
        assert(errorVisible());
        for (auto *window : QApplication::topLevelWidgets())
            if (window->isVisible()) window->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        manager.showDialog();
        assert(errorVisible());

        // A normal filesystem conflict on the second member. Preflight
        // must leave the first binary and existing metadata untouched.
        const auto saved = tools.filePath(QStringLiteral("saved-ffprobe"));
        assert(QFile::rename(ffprobe, saved));
        assert(QDir().mkpath(ffprobe));
        const auto marker = QDir(ffprobe).filePath(QStringLiteral("marker"));
        put(marker, second);
        manager.remove(id);
        assert(failures == 2 && get(ffmpeg) == first && get(saved) == second);
        assert(get(marker) == second && manager.version(id) == QStringLiteral("8.0"));
        assert(errorVisible());
        assert(QFile::remove(marker) && QDir().rmdir(ffprobe) && QFile::rename(saved, ffprobe));

        manager.remove(id);
        assert(failures == 2 && !QFile::exists(ffmpeg) && !QFile::exists(ffprobe));
        assert(!errorVisible());
    }
    vlc_object_delete(intf);
    libvlc_InternalDestroy(vlc);
}
