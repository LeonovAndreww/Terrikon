/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "terrikon/components.hpp"
#include "terrikon/media_task_limit.hpp"
#include "maininterface/compositor.hpp"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QPushButton>
#include <QStandardPaths>
#include <QThread>

#include <cassert>
#include <memory>

extern "C" {
const char vlc_module_name[] = "terrikon-components-test";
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

namespace {
const QString ffmpeg = QStringLiteral("ffmpeg");

bool await(const std::function<bool()> &condition)
{
    QElapsedTimer timeout;
    timeout.start();
    while (!condition() && timeout.elapsed() < 10000)
    {
        QApplication::processEvents();
        QThread::msleep(5);
    }
    return condition();
}

QPushButton *cancelButton()
{
    for (auto *window : QApplication::topLevelWidgets())
        if (window->isVisible())
            for (auto *button : window->findChildren<QPushButton *>())
                if (button->isVisible() && button->isEnabled() && button->text() == QStringLiteral("Cancel"))
                    return button;
    return nullptr;
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    assert(file.open(QIODevice::ReadOnly));
    return file.readAll();
}
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    assert(argc == 3);
    const QString state = QString::fromLocal8Bit(argv[1]);
    const QDir tools(QString::fromLocal8Bit(argv[2]));
    // Use the real Components UI, process signals, worker verification and
    // file replacement. Only the process PATH is local to this test.
    auto *vlc = libvlc_InternalCreate();
    assert(vlc);
    auto *intf = vlc_object_create<qt_intf_t>(vlc);
    assert(intf);
    terrikon::openMediaTasks();
    bool failed = false;
    auto manager = std::make_unique<terrikon::Components>(intf);
    QObject::connect(manager.get(), &terrikon::Components::failed, &app,
                     [&failed](const QString &, const QString &) { failed = true; });
    const auto noStage = [&] {
        return tools.entryList({QStringLiteral(".component-*")}, QDir::Dirs | QDir::Hidden).isEmpty()
               && !tools.exists(QStringLiteral("ffmpeg.lock"));
    };
    const auto installed = [&] {
        return readFile(tools.filePath(ffmpeg)) == QByteArray("fixture ffmpeg")
            && readFile(tools.filePath(QStringLiteral("ffprobe"))) == QByteArray("fixture ffprobe");
    };
    manager->showDialog();
    manager->install(ffmpeg);
    assert(await([&] { return !manager->busy(ffmpeg); }));
    assert(!failed && installed() && noStage());

    for (const auto &phase : {QStringLiteral("download"), QStringLiteral("tar")})
    {
        qputenv("TERRIKON_FIXTURE_PHASE", phase.toLatin1());
        QFile::remove(state + QStringLiteral("/phase-") + phase);
        manager->install(ffmpeg);
        assert(await([&] { return QFile::exists(state + QStringLiteral("/phase-") + phase); }));
        assert(cancelButton());
        cancelButton()->click();
        assert(await([&] { return !manager->busy(ffmpeg); }));
        assert(!failed && installed() && noStage());
    }
    qputenv("TERRIKON_FIXTURE_PHASE", "bad-checksum");
    manager->install(ffmpeg);
    assert(await([&] { return !manager->busy(ffmpeg); }));
    assert(failed && installed() && noStage());
    failed = false;
    // Cancellation does not mark failed, replace an existing binary or
    // leave the component locked; it can immediately be downloaded again.
    qunsetenv("TERRIKON_FIXTURE_PHASE");
    manager->install(ffmpeg);
    assert(await([&] { return !manager->busy(ffmpeg); }));
    assert(!failed && installed() && noStage());

    qputenv("TERRIKON_FIXTURE_PHASE", "download");
    QFile::remove(state + QStringLiteral("/phase-download"));
    manager->install(ffmpeg);
    assert(await([&] { return QFile::exists(state + QStringLiteral("/phase-download")); }));
    manager.reset();
    assert(installed() && noStage());
    terrikon::closeMediaTasks();
    vlc_object_delete(intf);
    libvlc_InternalDestroy(vlc);
    return 0;
}
