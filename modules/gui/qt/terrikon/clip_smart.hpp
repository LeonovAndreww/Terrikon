// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef TERRIKON_CLIP_SMART_HPP
#define TERRIKON_CLIP_SMART_HPP

#include <QList>
#include <QStringList>

namespace terrikon
{

struct SmartClipPass
{
    QStringList arguments;
    double duration = 0.;
};

struct SmartClip
{
    QList<SmartClipPass> passes;
    QString manifest;
    QString error;
    double start = 0.;
    double length = 0.;
    double decodeLead = 0.;
    QList<qint64> presentation; // Relative selected frame timestamps in microseconds.
    qsizetype frames = 0;
    qsizetype copiedFrames = 0;
    QStringList subtitleFiles;
    QStringList subtitleLanguages;
};

// Create only private video parts. The caller owns final audio/subtitle
// selection, progress, cancellation and publication of the resulting file.
SmartClip planSmartClip(const QString &ffprobe, const QString &input,
                        const QString &staging, double start, double end);

QStringList smartClipMux(const SmartClip &selection, const QString &input,
                         QStringList audio, const QString &output);

QString validateSmartClip(const QString &ffprobe, const QString &output,
                          const QList<qint64> &presentation, double duration);

} // namespace terrikon

#endif
