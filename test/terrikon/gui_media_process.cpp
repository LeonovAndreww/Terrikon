/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "terrikon/gui_media_process.hpp"
#include "terrikon/preview_stage_producer.hpp"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QPointer>
#include <QThread>
#include <QTemporaryDir>
#include <cassert>
#include <memory>

static int warnings = 0;
static void messageHandler(QtMsgType type, const QMessageLogContext &, const QString &message)
{
    if (type == QtWarningMsg && message.contains(QStringLiteral("Destroyed while process")))
        ++warnings;
}

static void start(QProcess *process)
{
    process->start(QCoreApplication::applicationFilePath(), {QStringLiteral("--child")});
    assert(process->waitForStarted(2000));
    assert(process->state() == QProcess::Running);
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (app.arguments().contains(QStringLiteral("--child")))
    {
        // A small ordinary child, not a deliberately stuck device or OS task.
        QThread::msleep(5000);
        return 0;
    }
    qInstallMessageHandler(messageHandler);
    if (app.arguments().contains(QStringLiteral("--old")))
    {
        // Before the coordinator, a view/application parent could destroy
        // its still-running QProcess and invoke Qt's implicit kill/wait.
        auto parent = std::make_unique<QObject>();
        auto *process = new QProcess(parent.get());
        start(process);
        parent.reset();
        assert(warnings == 0);
        return 0;
    }

    auto first = std::make_unique<QObject>();
    auto second = std::make_unique<QObject>();
    auto *clip = new terrikon::GuiMediaProcess(first.get());
    auto *download = new terrikon::GuiMediaProcess(second.get());
    auto *preview = new terrikon::GuiMediaProcess(first.get());
    start(clip);
    start(download);
    start(preview);
    terrikon::retireGuiMediaProcess(preview);
    const QPointer<QProcess> retired(preview);

    // A stopped previous quick batch can still be queued for deletion
    // while the next producer writes the same stage. Only the latter's
    // reaping may mark the shared stage finished.
    QTemporaryDir stage;
    assert(stage.isValid());
    assert(terrikon::preview_stage_producer::starting(stage.path()));
    auto *oldBatch = new terrikon::GuiMediaProcess(first.get());
    int producersReaped = 0;
    oldBatch->setShutdownReapedHook([&] { producersReaped += 100; });
    assert(terrikon::preview_stage_producer::started(stage.path(), preview->processId()));
    assert(!terrikon::preview_stage_producer::inactive(stage.path()));
    preview->setShutdownReapedHook([&] {
        assert(preview->state() == QProcess::NotRunning);
        assert(terrikon::preview_stage_producer::finished(stage.path()));
        ++producersReaped;
    });

    int callbacks = 0;
    auto fileOwner = std::make_shared<int>(42);
    auto retiredOwner = std::make_shared<int>(42);
    std::weak_ptr<int> fileLifetime = fileOwner;
    std::weak_ptr<int> retiredLifetime = retiredOwner;
    QObject::connect(clip, &QProcess::finished, clip, [fileOwner, &callbacks] {
        ++callbacks;
    });
    QObject::connect(preview, &QProcess::finished, preview, [retiredOwner, &callbacks] {
        ++callbacks;
    });
    QObject::connect(download, &QProcess::finished, second.get(), [&callbacks] {
        ++callbacks;
    });
    fileOwner.reset();
    retiredOwner.reset();

    int overrun = 0;
    QElapsedTimer elapsed;
    elapsed.start();
    terrikon::GuiMediaProcess::shutdownAll([&](int remaining) { overrun = remaining; });
    assert(overrun == 0 && elapsed.elapsed() < 2000);
    assert(clip->state() == QProcess::NotRunning && download->state() == QProcess::NotRunning);
    assert(!retired && retiredLifetime.expired());
    assert(producersReaped == 1 && terrikon::preview_stage_producer::inactive(stage.path()));
    assert(!fileLifetime.expired()); // captures kept until actual process destruction
    assert(callbacks == 0);
    first.reset();
    second.reset();
    assert(fileLifetime.expired() && warnings == 0);

    // Exercise the fail-closed remaining-process branch without a stuck
    // child: give an otherwise normal child a zero-millisecond budget.
    auto owner = std::make_unique<QObject>();
    auto *ordinary = new terrikon::GuiMediaProcess(owner.get());
    start(ordinary);
    elapsed.restart();
    terrikon::GuiMediaProcess::stop({ordinary}, 0, [&](int remaining) { overrun = remaining; });
    assert(overrun == 1 && ordinary->state() == QProcess::NotRunning);
    assert(elapsed.elapsed() < 2000);
    owner.reset();
    assert(warnings == 0);
    qInstallMessageHandler(nullptr);
}
