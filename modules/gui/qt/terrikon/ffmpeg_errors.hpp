/*****************************************************************************
 * ffmpeg_errors.hpp: what ffmpeg said about a failure, without private names
 *****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *****************************************************************************/

#ifndef TERRIKON_FFMPEG_ERRORS_HPP
#define TERRIKON_FFMPEG_ERRORS_HPP

#include <QByteArray>
#include <QFileInfo>
#include <QRegularExpression>
#include <QString>
#include <QStringList>

#include <algorithm>

namespace terrikon {

// Keeps the end of the output. It always begins with a whole line: the rest
// of a path cut in two would not be recognized below. ffmpeg cuts its own
// lines at 1 KiB, so there is always a line end to find.
inline void appendFfmpegErrors(QByteArray &errors, const QByteArray &output)
{
    constexpr qsizetype limit = 4096;
    errors += output;
    if (errors.size() > limit)
    {
        errors = errors.right(limit);
        errors.remove(0, errors.indexOf('\n') + 1);
    }
}

// The last lines for the log. The input and the private folder of the output
// become placeholders. What could still be a name is left out: anything in
// quotes, and every line with another path or with letters outside ASCII.
inline QString ffmpegErrorSummary(const QByteArray &errors, const QString &input,
                                  const QString &outputDirectory)
{
    QString text = QString::fromUtf8(errors);
    const auto hide = [&text](const QString &name, const QString &placeholder) {
        if (name.isEmpty())
            return;
        // Native separator conversion is platform-dependent. ffmpeg output
        // and saved paths can use either spelling, including on Linux.
        QString slash = name;
        slash.replace(QLatin1Char('\\'), QLatin1Char('/'));
        QString backslash = slash;
        backslash.replace(QLatin1Char('/'), QLatin1Char('\\'));
        text.replace(slash, placeholder, Qt::CaseInsensitive);
        text.replace(backslash, placeholder, Qt::CaseInsensitive);
    };
    hide(input, QStringLiteral("<input>"));
    if (!outputDirectory.isEmpty())
        hide(outputDirectory + QLatin1Char('/'), QStringLiteral("<output>"));
    QString inputName = input;
    inputName.replace(QLatin1Char('\\'), QLatin1Char('/'));
    hide(QFileInfo(inputName).fileName(), QStringLiteral("<input>"));

    static const QRegularExpression lineEnd(QStringLiteral("[\\r\\n]+"));
    static const QRegularExpression quoted(QStringLiteral("(['\"]).*\\1"));
    QStringList lines;
    for (QString line : text.split(lineEnd, Qt::SkipEmptyParts))
    {
        line = line.trimmed().replace(quoted, QStringLiteral("'...'"));
        QString paths = line;
        paths.remove(QLatin1String("Input/output error"));
        const bool plain = std::all_of(line.cbegin(), line.cend(), [](QChar c) {
            return c.unicode() >= 0x20 && c.unicode() < 0x7f;
        });
        if (line.isEmpty() || !plain || paths.contains(QLatin1Char('/')) || paths.contains(QLatin1Char('\\')))
            continue;
        lines.append(line.left(200));
    }
    return lines.mid(std::max<qsizetype>(0, lines.size() - 4)).join(QLatin1String("; "));
}

}

#endif
