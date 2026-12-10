// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../modules/gui/qt/terrikon/clip_smart.hpp"

#include <QCoreApplication>
#include <QProcess>
#include <iostream>

static bool run(const QStringList &args)
{
    QProcess proc;
    proc.setProgram(QStringLiteral("ffmpeg"));
    proc.setArguments(args);
    proc.setProcessChannelMode(QProcess::SeparateChannels);
    proc.start(QIODevice::ReadOnly);
    if (!proc.waitForFinished(45000))
    {
        proc.kill();
        proc.waitForFinished();
        return false;
    }
    if (proc.exitCode() || proc.exitStatus() != QProcess::NormalExit)
    {
        std::cerr << proc.readAllStandardError().constData();
        return false;
    }
    return true;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc != 6)
        return 2;
    const auto input = QString::fromLocal8Bit(argv[1]);
    const auto output = QString::fromLocal8Bit(argv[2]);
    const auto stage = QString::fromLocal8Bit(argv[3]);
    const auto selection = terrikon::planSmartClip(QStringLiteral("ffprobe"), input, stage,
        QByteArray(argv[4]).toDouble(), QByteArray(argv[5]).toDouble());
    if (!selection.error.isEmpty())
    {
        std::cerr << qPrintable(selection.error) << '\n';
        return 3;
    }
    for (const auto &pass : selection.passes)
        if (!run(pass.arguments))
            return 4;
    if (!run(terrikon::smartClipMux(selection, input,
                                   {QStringLiteral("-map"), QStringLiteral("0:a?"),
                                    QStringLiteral("-c:a"), QStringLiteral("aac")}, output)))
        return 4;
    const auto error = terrikon::validateSmartClip(QStringLiteral("ffprobe"), output, selection.presentation, selection.length);
    if (!error.isEmpty())
    {
        std::cerr << qPrintable(error) << '\n';
        return 5;
    }
    std::cout << "frames=" << selection.frames << " copied=" << selection.copiedFrames << '\n';
}
