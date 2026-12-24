/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "terrikon/components.hpp"
#include "terrikon/media_task_limit.hpp"
#include "maininterface/compositor.hpp"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QPushButton>
#include <QStandardPaths>
#include <QThread>

#include <cassert>
#include <atomic>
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

struct BlockedWorkers
{
    struct Gate {
        std::atomic_bool released{false};
        std::atomic_int started{0};
        std::atomic_int ended{0};
    };
    std::shared_ptr<Gate> gate = std::make_shared<Gate>();
    int count;

    BlockedWorkers(terrikon::MediaTaskLane lane, int count) : count(count)
    {
        for (int i = 0; i < count; ++i)
        {
            bool launched = false;
            assert(await([&] {
                if (!launched)
                    launched = terrikon::launchMediaTask(lane, [g = gate] {
                        ++g->started;
                        while (!g->released)
                            QThread::msleep(5);
                        ++g->ended;
                    });
                return launched;
            }));
        }
        assert(await([&] { return gate->started == count; }));
    }

    void release()
    {
        gate->released = true;
        assert(await([&] { return gate->ended == count; }));
    }

    ~BlockedWorkers() { release(); }
};

bool waitingForVerification()
{
    for (auto *window : QApplication::topLevelWidgets())
        if (window->isVisible())
            for (auto *label : window->findChildren<QLabel *>())
                if (label->text() == QStringLiteral("Waiting to verify the download…"))
                    return true;
    return false;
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
    {
        // Background work must not take the User lane's permits.
        BlockedWorkers background(terrikon::MediaTaskLane::Background, 3);
        manager->install(ffmpeg);
        assert(await([&] { return !manager->busy(ffmpeg); }));
        assert(!failed && installed() && noStage());
    }

    {
        BlockedWorkers user(terrikon::MediaTaskLane::User, 2);
        qputenv("TERRIKON_FIXTURE_PHASE", "queued");
        const auto awaitStaged = [&] {
            assert(await([&] { return !manager->busy(ffmpeg) || waitingForVerification(); }));
            assert(manager->busy(ffmpeg) && !failed && waitingForVerification());
            const auto stages = tools.entryList({QStringLiteral(".component-*")}, QDir::Dirs | QDir::Hidden);
            assert(stages.size() == 1 && tools.exists(QStringLiteral("ffmpeg.lock")));
            const QDir stage(tools.filePath(stages.first()));
            assert(QFileInfo(stage.filePath(QStringLiteral("download"))).size() > 0);
            assert(QFileInfo(stage.filePath(QStringLiteral("sha256"))).size() > 0);
            assert(installed());
        };

        manager->install(ffmpeg);
        awaitStaged();
        assert(cancelButton());
        cancelButton()->click();
        assert(await([&] { return !manager->busy(ffmpeg); }));
        assert(!failed && installed() && noStage());

        // Retry while the lane is still occupied. The cancelled request
        // must not keep the lock or publish anything when a worker frees.
        manager->install(ffmpeg);
        awaitStaged();
        user.release();
        assert(await([&] { return !manager->busy(ffmpeg); }));
        assert(!failed && noStage());
        assert(readFile(tools.filePath(ffmpeg)) == QByteArray("candidate ffmpeg"));
        assert(readFile(tools.filePath(QStringLiteral("ffprobe"))) == QByteArray("candidate ffprobe"));
    }

    qunsetenv("TERRIKON_FIXTURE_PHASE");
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
