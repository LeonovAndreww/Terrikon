/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "terrikon/gui_media_process.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QDir>
#include <QTemporaryDir>
#include <cassert>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    assert(argc == 2);
    QTemporaryDir package;
    assert(package.isValid());
    const QString launcher = package.filePath(QStringLiteral("terrikon"));
    assert(QFile::copy(QString::fromLocal8Bit(argv[1]), launcher));
    assert(QFile::setPermissions(launcher, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    assert(QDir().mkpath(package.filePath(QStringLiteral("tools"))));
    const QString tool = package.filePath(QStringLiteral("tools/ffmpeg"));
    QFile source(tool);
    assert(source.open(QIODevice::WriteOnly));
    assert(source.write("#!/bin/sh\nif [ \"$1\" = echo ]; then printf '%s' \"$2\"; exit 7; fi\n"
                        "sleep 60 &\necho ready\nwait\n") > 0);
    source.close();
    assert(source.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));

    QProcess normal;
    terrikon::startMediaHelperWithLauncher(normal, launcher, tool,
                                         {QStringLiteral("echo"), QStringLiteral("a b\\c")});
    assert(normal.waitForFinished(3000));
    assert(normal.exitCode() == 7 && normal.readAllStandardOutput() == "a b\\c");
    assert(terrikon::mediaHelperProgram(normal) == tool);

    QProcess worker;
    terrikon::startMediaHelperWithLauncher(worker, launcher, tool, {QStringLiteral("block")});
    assert(worker.waitForReadyRead(3000));
    terrikon::closeMediaHelpers();
    assert(terrikon::mediaHelperStopRequested(worker));
    terrikon::openMediaHelpers();
    assert(terrikon::mediaHelperStopRequested(worker));
    terrikon::killMediaHelper(&worker);
    assert(worker.waitForFinished(2000));
    terrikon::closeMediaHelpers();
    QProcess refused;
    terrikon::startMediaHelperWithLauncher(refused, launcher, tool, {QStringLiteral("block")});
    assert(!refused.waitForStarted(1000));
    terrikon::openMediaHelpers();

    int reaped = 0;
    int overrun = 0;
    QList<terrikon::GuiMediaProcess *> children;
    for (int i = 0; i < 4; ++i)
    {
        auto *process = new terrikon::GuiMediaProcess(&app);
        process->setShutdownReapedHook([&] { ++reaped; });
        terrikon::startMediaHelperWithLauncher(*process, launcher, tool, {QStringLiteral("block")});
        assert(process->waitForReadyRead(3000));
        assert(process->readAllStandardOutput().contains("ready"));
        children.append(process);
    }
    QElapsedTimer timer;
    timer.start();
    terrikon::GuiMediaProcess::shutdownAll([&](int count) { overrun += count; });
    assert(timer.elapsed() < 2000 && overrun == 0 && reaped == 4);
    for (auto *process : children)
    {
        assert(process->state() == QProcess::NotRunning);
        delete process;
    }
    qInfo("PASS Qt four simultaneous supervised helpers reaped within shared deadline");
}
