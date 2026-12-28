/*****************************************************************************
 * media_tools.cpp: clip export, waveforms and thumbnails through ffmpeg
 *****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/
#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "qt.hpp"
#include "media_tools.hpp"
#include "preview_cache_generation.hpp"
#include "preview_stage_producer.hpp"
#include "preview_cache_legacy.hpp"
#include "windows_explorer.hpp"
#include "clip_publish.hpp"
#include "ffmpeg_errors.hpp"
#include "gui_media_process.hpp"
#include "clipboard_clips.hpp"
#include "components.hpp"
#include "dialogs/dialogs/dialogmodel.hpp"

#include <vlc_configuration.h>

#include <QClipboard>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QTimer>
#include <QSaveFile>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMimeData>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QElapsedTimer>
#include <QDeadlineTimer>
#include "clip_audio.hpp"
#include "clip_packets.hpp"
#include <QMutex>
#include <QWaitCondition>
#include <QLockFile>
#include "thumbnail_index.hpp"
#include <QTextStream>
#include "waveform_peaks.hpp"
#include <QUrl>
#include <QWindow>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#ifndef _WIN32
# include <sys/resource.h>
#endif

#include <algorithm>
#include <utility>
#include <memory>
#include <limits>
#include <numeric>
#include <optional>
#include <cmath>
#if defined(__linux__)
# include <sys/vfs.h>
#endif

#ifdef _WIN32
# include <windows.h>
#endif

namespace terrikon {

QString findTool(const QString &name)
{
#ifdef _WIN32
    const QString exe = name + QStringLiteral(".exe");
#else
    const QString exe = name;
#endif
    const QDir appDir(QCoreApplication::applicationDirPath());
    /* the components Terrikon downloads itself go where it can write
     * without administrator rights: %LOCALAPPDATA%\terrikon\tools */
    const QDir local(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
                     + QStringLiteral("/terrikon/tools"));
    for (const QString &candidate : { local.filePath(exe), appDir.filePath(exe),
                                      appDir.filePath(QStringLiteral("tools/") + exe) })
    {
        if (QFileInfo(candidate).isExecutable())
            return candidate;
    }
    return QStandardPaths::findExecutable(name);
}

static bool waitForClipHelper(QProcess &process, int timeout, const std::atomic_bool *cancelled)
{
    const QDeadlineTimer deadline(timeout);
    bool done = false;
    while ((!cancelled || !*cancelled) && !mediaHelperStopRequested(process) && !deadline.hasExpired())
    {
        done = process.waitForFinished(std::min<qint64>(100, deadline.remainingTime()));
        if (done || process.state() == QProcess::NotRunning)
            break;
    }
    if (process.state() != QProcess::NotRunning)
    {
        killMediaHelper(&process);
        process.waitForFinished(1000);
    }
    return done && (!cancelled || !*cancelled) && !mediaHelperStopRequested(process)
        && process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
}

// Each exporter and its in-flight workers share this bounded cache.
// A worker may outlive its UI or application; never use destructible
// function-static Qt objects from that worker.
struct ClipProbeCache
{
    QMutex mutex;
    QHash<QString, QStringList> encoders;
    QHash<QString, bool> mp4;
};

/* Cache successful probes by executable identity. A missing component,
 * a timed-out launch or a subsequently installed build must not determine
 * encoder choices for the rest of the session. Called from workers. */
static QStringList probeEncoders(ClipProbeCache &state, const std::atomic_bool *cancelled = nullptr)
{
    if (cancelled && *cancelled)
        return {};
    const QString ffmpeg = findTool(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty())
        return {};
    const QFileInfo info(ffmpeg);
    const QString key = ffmpeg + QLatin1Char('|') + QString::number(info.size()) + QLatin1Char('|')
                      + QString::number(info.lastModified().toMSecsSinceEpoch());
    {
        QMutexLocker locker(&state.mutex);
        if (const auto hit = state.encoders.constFind(key); hit != state.encoders.constEnd())
            return hit.value();
    }
    QProcess process;
    process.setStandardErrorFile(QProcess::nullDevice());
    startMediaHelper(process, ffmpeg, { QStringLiteral("-hide_banner"), QStringLiteral("-encoders") });
    if (!waitForClipHelper(process, 5000, cancelled))
        return {};
    QStringList encoders;
    const QRegularExpression line(QStringLiteral("^\\s*V\\S*\\s+(\\S+)"));
    for (const QString &text : QString::fromUtf8(process.readAllStandardOutput()).split(QLatin1Char('\n')))
        if (const auto match = line.match(text); match.hasMatch())
            encoders << match.captured(1);
    if (cancelled && *cancelled)
        return {};
    if (!encoders.isEmpty())
    {
        QMutexLocker locker(&state.mutex);
        if (state.encoders.size() >= 16)
            state.encoders.clear();
        state.encoders.insert(key, encoders);
    }
    return encoders;
}

/* A process that cannot start sends errorOccurred(FailedToStart) and never
 * finished(): the finished handlers, which all take a crash as a failure,
 * are run anyway, so nothing waits for it forever */
static QProcess *watched(QProcess *process)
{
    QObject::connect(process, &QProcess::errorOccurred, process, [process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            emit process->finished(-1, QProcess::CrashExit);
    });
    return process;
}

static std::optional<QByteArray> runClipProbe(const QStringList &args,
                                                const std::atomic_bool *cancelled)
{
    const auto isCancelled = [cancelled] { return cancelled && *cancelled; };
    if (isCancelled())
        return std::nullopt;
    const QString ffprobe = findTool(QStringLiteral("ffprobe"));
    if (ffprobe.isEmpty() || isCancelled())
        return std::nullopt;

    constexpr qsizetype maxOutput = 8 * 1024 * 1024;
    QByteArray output;
    bool overflow = false;
    QProcess process;
    process.setStandardErrorFile(QProcess::nullDevice());
    const auto collect = [&] {
        const auto chunk = process.readAllStandardOutput();
        if (overflow)
            return;
        if (chunk.size() > maxOutput - output.size())
        {
            overflow = true;
            if (process.state() != QProcess::NotRunning)
                killMediaHelper(&process);
        }
        else
            output.append(chunk);
    };
    QObject::connect(&process, &QProcess::readyReadStandardOutput, &process, collect);
    startMediaHelper(process, ffprobe, args);
    if (!waitForClipHelper(process, 4000, cancelled))
        return std::nullopt;
    collect();
    return overflow ? std::nullopt : std::optional<QByteArray>(std::move(output));
}

static std::optional<QList<int>> probeAudioChannels(const QString &input,
                                                    const std::atomic_bool *cancelled)
{
    const auto result = runClipProbe(
        { QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-select_streams"),
          QStringLiteral("a"), QStringLiteral("-show_entries"), QStringLiteral("stream=channels"),
          QStringLiteral("-of"), QStringLiteral("json"), input }, cancelled);
    if (!result)
        return std::nullopt;
    const auto streams = QJsonDocument::fromJson(*result).object().value(QStringLiteral("streams"));
    if (!streams.isArray())
        return std::nullopt;
    QList<int> channels;
    for (const auto &stream : streams.toArray())
        channels << stream.toObject().value(QStringLiteral("channels")).toInt();
    return channels;
}

static QList<int> audioRates(const QList<int> &channels, const QList<int> &selected,
                            bool all, bool mix, bool sizeLimited)
{
    QList<int> rates;
    if (all)
    {
        for (int count : channels)
            rates << clipAacKbps(count, sizeLimited);
    }
    else for (int index : selected)
    {
        rates << clipAacKbps(channels.value(index), sizeLimited);
        if (mix) // amix negotiates the layout of the first selected track
            break;
    }
    return rates;
}

/* Only copied streams constrain the output container. Probe failures
 * cannot certify a copy for MP4; it is still safe to use Matroska. */
static std::optional<bool> probeFitsMp4(const QString &input, bool videoCopied, bool audioCopied,
                                        bool allAudio, const QList<int> &audioTracks,
                                        const std::atomic_bool *cancelled)
{
    const auto output = runClipProbe(
        { QStringLiteral("-v"), QStringLiteral("error"),
          QStringLiteral("-show_entries"), QStringLiteral("stream=codec_type,codec_name:stream_disposition=attached_pic"),
          QStringLiteral("-of"), QStringLiteral("csv=p=0"), input }, cancelled);
    if (!output)
        return std::nullopt;
    const QStringList videoOk = { QStringLiteral("h264"), QStringLiteral("hevc"), QStringLiteral("av1"),
                                         QStringLiteral("mpeg4"), QStringLiteral("vp9") };
    const QStringList audioOk = { QStringLiteral("aac"), QStringLiteral("mp3"), QStringLiteral("opus"),
                                         QStringLiteral("flac"), QStringLiteral("ac3"), QStringLiteral("eac3"),
                                         QStringLiteral("alac") };
    bool videoSeen = false, found = false;
    int audioIndex = 0;
    for (const QString &line : QString::fromUtf8(*output).split(QLatin1Char('\n')))
    {
        const QStringList f = line.trimmed().split(QLatin1Char(','));
        if (f.size() < 2)
            continue;
        const QString &codec = f[0], &type = f[1];
        const bool cover = f.size() > 2 && f[2] == QLatin1String("1");
        if (type == QLatin1String("video") && !cover && !videoSeen)
        {
            found = videoSeen = true;
            if (videoCopied && !videoOk.contains(codec))
                return false;
        }
        else if (type == QLatin1String("audio"))
        {
            found = true;
            if (audioCopied && (allAudio || audioTracks.contains(audioIndex)) && !audioOk.contains(codec))
                return false;
            ++audioIndex;
        }
    }
    return found ? std::optional<bool>(true) : std::nullopt;
}

static bool fitsMp4(ClipProbeCache &state, const QString &input, bool videoCopied, bool audioCopied,
                    bool allAudio, const QList<int> &audioTracks, const std::atomic_bool *cancelled)
{
    if (!videoCopied && !audioCopied)
        return true;
    const QFileInfo info(input);
    QString key = input + QLatin1Char('|') + QString::number(info.size()) + QLatin1Char('|')
        + QString::number(info.lastModified().toMSecsSinceEpoch()) + QLatin1Char('|')
        + QLatin1Char(videoCopied ? '1' : '0') + QLatin1Char(audioCopied ? '1' : '0')
        + QLatin1Char(allAudio ? '1' : '0');
    for (const int track : audioTracks)
        key += QLatin1Char('|') + QString::number(track);
    {
        QMutexLocker lock(&state.mutex);
        if (const auto it = state.mp4.constFind(key); it != state.mp4.constEnd())
            return it.value();
    }
    const auto fits = probeFitsMp4(input, videoCopied, audioCopied, allAudio, audioTracks, cancelled);
    if (fits.has_value())
    {
        // A transient ffprobe failure or a missing component must not stick.
        QMutexLocker lock(&state.mutex);
        if (state.mp4.size() >= 64)
            state.mp4.clear();
        state.mp4.insert(key, *fits);
    }
    return fits.value_or(false);
}

struct SubtitleTrack
{
    int streamIndex;
    QString codec;
    QString language;
    QString title;
    bool forced = false;
    bool isDefault = false;
};

static std::optional<qint64> subtitleTimestampUs(const QJsonValue &value)
{
    bool ok = false;
    const double seconds = value.toString().toDouble(&ok);
    if (!ok || !std::isfinite(seconds) || std::abs(seconds) > 1e12)
        return std::nullopt;
    return std::llround(seconds * 1e6);
}

/* Each subtitle track, in order; nullopt when ffprobe cannot tell (not
 * the same as a file without subtitles) */
static std::optional<QVector<SubtitleTrack>> subtitleTracks(const QString &input,
                                                            const std::atomic_bool *cancelled,
                                                            qint64 *originUs = nullptr)
{
    const auto output = runClipProbe(
        { QStringLiteral("-v"), QStringLiteral("error"),
          QStringLiteral("-select_streams"), QStringLiteral("s"),
          QStringLiteral("-show_entries"), QStringLiteral("stream=index,codec_name:stream_tags=language,title,handler_name"
                                                         ":stream_disposition=forced,default:format=start_time"),
          QStringLiteral("-of"), QStringLiteral("json"), input }, cancelled);
    if (!output)
        return std::nullopt;
    const QJsonDocument doc = QJsonDocument::fromJson(*output);
    if (!doc.isObject())
        return std::nullopt;
    const auto object = doc.object();
    if (originUs)
    {
        const auto format = object.value(QStringLiteral("format")).toObject();
        *originUs = subtitleTimestampUs(format.value(QStringLiteral("start_time"))).value_or(0);
    }
    QVector<SubtitleTrack> tracks;
    for (const QJsonValue &value : object.value(QStringLiteral("streams")).toArray())
    {
        const QJsonObject stream = value.toObject();
        const QJsonObject tags = stream.value(QStringLiteral("tags")).toObject();
        const QJsonObject disposition = stream.value(QStringLiteral("disposition")).toObject();
        /* An MP4 track keeps its name as the handler name */
        QString title = tags.value(QStringLiteral("title")).toString();
        if (title.isEmpty())
        {
            title = tags.value(QStringLiteral("handler_name")).toString();
            if (title == QLatin1String("SubtitleHandler"))
                title.clear(); /* the muxer's own placeholder, not a name */
        }
        tracks.push_back({ stream.value(QStringLiteral("index")).toInt(-1),
                           stream.value(QStringLiteral("codec_name")).toString(),
                           tags.value(QStringLiteral("language")).toString(),
                           title,
                           disposition.value(QStringLiteral("forced")).toInt() != 0,
                           disposition.value(QStringLiteral("default")).toInt() != 0 });
    }
    return tracks;
}

static bool isTextSubtitle(const QString &codec)
{
    const QStringList text = { QStringLiteral("subrip"), QStringLiteral("srt"), QStringLiteral("ass"),
                                      QStringLiteral("ssa"), QStringLiteral("webvtt"), QStringLiteral("mov_text"),
                                      QStringLiteral("text") };
    return text.contains(codec);
}

struct SubtitleOverlapScan
{
    QList<SubtitleOverlap> overlaps;
    std::optional<qint64> checkedThroughUs;
    bool incomplete = false;
};

// Inspect source packets before MP4 can shorten overlapping cues. Seeking
// with a lead-in retains ordinary cues already in progress, but cannot
// prove what was in a cue that began arbitrarily far before the seek.
static std::optional<SubtitleOverlapScan> subtitleOverlaps(const QString &input, double start,
                                                           double end, const std::atomic_bool *cancelled)
{
    qint64 originUs = 0;
    const auto tracks = subtitleTracks(input, cancelled, &originUs);
    if (!tracks)
        return std::nullopt;

    QHash<int, QList<SubtitleOverlap>> timing;
    for (const SubtitleTrack &track : *tracks)
    {
        // Ordinary mov_text tracks are already a non-overlapping MP4 timeline.
        if (isTextSubtitle(track.codec) && track.codec != QLatin1String("mov_text"))
        {
            if (track.streamIndex < 0)
                return std::nullopt;
            timing.insert(track.streamIndex, {});
        }
    }
    if (timing.isEmpty())
        return SubtitleOverlapScan{};

    const double first = std::max(0., start - clipSubtitleSeekPreroll);
    const double after = end + clipSubtitleScanTail;
    const double origin = originUs / 1e6;
    const QString interval = (first > 0. ? QString::number(origin + first, 'f', 6) : QString())
        + QLatin1Char('%') + QString::number(origin + after, 'f', 6);
    const auto data = runClipProbe(
        { QStringLiteral("-v"), QStringLiteral("error"),
          QStringLiteral("-select_streams"), QStringLiteral("s"),
          QStringLiteral("-read_intervals"), interval,
          QStringLiteral("-show_entries"), QStringLiteral("packet=stream_index,pts_time,duration_time"),
          QStringLiteral("-of"), QStringLiteral("json"), input }, cancelled);
    if (!data)
        return std::nullopt;
    const auto json = QJsonDocument::fromJson(*data);
    if (!json.isObject())
        return std::nullopt;

    const auto packets = json.object().value(QStringLiteral("packets"));
    if (!packets.isArray())
        return std::nullopt;

    SubtitleOverlapScan scan{{}, std::llround(after * 1e6)};
    for (const auto &value : packets.toArray())
    {
        const auto packet = value.toObject();
        const auto stream = timing.find(packet.value(QStringLiteral("stream_index")).toInt(-1));
        if (stream == timing.end())
            continue;
        const auto pts = subtitleTimestampUs(packet.value(QStringLiteral("pts_time")));
        const auto duration = subtitleTimestampUs(packet.value(QStringLiteral("duration_time")));
        if (!pts || !duration || *duration <= 0)
        {
            scan.incomplete = true;
            continue;
        }
        const auto cueStart = *pts - originUs;
        const auto cueEnd = cueStart + *duration;
        if (first > 0. && subtitleCueAtSeekEdge(cueStart / 1e6, cueEnd / 1e6, start))
            scan.incomplete = true;
        stream->append({ cueStart, cueEnd });
    }

    for (auto &stream : timing)
    {
        std::sort(stream.begin(), stream.end(), [](const auto &a, const auto &b) {
            return a.startUs < b.startUs;
        });
        qint64 lastEnd = std::numeric_limits<qint64>::min();
        for (const SubtitleOverlap &cue : stream)
        {
            if (cue.startUs < lastEnd)
                scan.overlaps.append({ cue.startUs, std::min(cue.endUs, lastEnd) });
            lastEnd = std::max(lastEnd, cue.endUs);
        }
    }
    return scan;
}

static QString uncheckedSubtitleTimingNote()
{
    return qtr("Some subtitle timing could not be verified.");
}

static void appendClipNote(QString &note, const QString &addition)
{
    if (!addition.isEmpty())
    {
        if (!note.isEmpty())
            note += QLatin1Char(' ');
        note += addition;
    }
}

static void noteUncheckedSubtitleTiming(QString &note)
{
    const QString warning = uncheckedSubtitleTimingNote();
    if (!note.contains(warning))
        appendClipNote(note, warning);
}

static QString overlappingSubtitlesError()
{
    return qtr("Overlapping subtitle cues need an MKV output.");
}

struct SubtitleCue
{
    double start;
    double end;
    QString text;
};

static QRegularExpression subtitleTimeFormat()
{
    return QRegularExpression(QStringLiteral("^(\\d+):(\\d\\d):(\\d\\d)[,.](\\d{1,3})$"));
}

/* "HH:MM:SS,mmm" in seconds, -1 when it is not one */
static double srtTime(QStringView t, const QRegularExpression &format)
{
    const auto m = format.matchView(t.trimmed());
    if (!m.hasMatch())
        return -1.;
    return m.capturedView(1).toInt() * 3600. + m.capturedView(2).toInt() * 60.
         + m.capturedView(3).toInt() + m.capturedView(4).toString().leftJustified(3, QLatin1Char('0')).toInt() / 1000.;
}

static QString srtStamp(double seconds)
{
    const qint64 ms = qint64(std::llround(std::max(seconds, 0.) * 1000.));
    return QStringLiteral("%1:%2:%3,%4")
        .arg(ms / 3600000, 2, 10, QLatin1Char('0'))
        .arg(ms / 60000 % 60, 2, 10, QLatin1Char('0'))
        .arg(ms / 1000 % 60, 2, 10, QLatin1Char('0'))
        .arg(ms % 1000, 3, 10, QLatin1Char('0'));
}

static QVector<SubtitleCue> readSrt(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QString all = QString::fromUtf8(file.readAll()).replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    QVector<SubtitleCue> cues;
    const auto format = subtitleTimeFormat();
    for (const QString &block : all.split(QStringLiteral("\n\n"), Qt::SkipEmptyParts))
    {
        QStringList lines = block.split(QLatin1Char('\n'));
        while (!lines.isEmpty() && !lines.first().contains(QStringLiteral("-->")))
            lines.removeFirst();
        if (lines.isEmpty())
            continue;
        const QString timing = lines.takeFirst();
        const qsizetype arrow = timing.indexOf(QStringLiteral("-->"));
        const double from = srtTime(QStringView(timing).left(arrow), format);
        const double to = srtTime(QStringView(timing).mid(arrow + 3).trimmed().split(QLatin1Char(' ')).first(), format);
        if (from < 0. || to < from || lines.isEmpty())
            continue;
        cues.push_back({ from, to, lines.join(QLatin1Char('\n')) });
    }
    return cues;
}

/* The cues shown between start and end, cut to that range and moved to
 * start at zero: a cue begun before the start keeps its tail, the last
 * one does not run past the end */
static QVector<SubtitleCue> clipCues(const QVector<SubtitleCue> &cues, double start, double end)
{
    QVector<SubtitleCue> kept;
    for (const SubtitleCue &cue : cues)
    {
        const double from = std::max(cue.start, start), to = std::min(cue.end, end);
        if (to - from >= 0.01)
            kept.push_back({ from - start, to - start, cue.text });
    }
    return kept;
}

static bool writeSrt(const QString &path, const QVector<SubtitleCue> &cues)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    QString out;
    for (qsizetype i = 0; i < cues.size(); ++i)
        out += QStringLiteral("%1\n%2 --> %3\n%4\n\n")
                   .arg(i + 1).arg(srtStamp(cues[i].start), srtStamp(cues[i].end), cues[i].text);
    return file.write(out.toUtf8()) >= 0 && file.flush();
}

static QString assStamp(qint64 centiseconds)
{
    return QStringLiteral("%1:%2:%3.%4")
        .arg(centiseconds / 360000)
        .arg(centiseconds / 6000 % 60, 2, 10, QLatin1Char('0'))
        .arg(centiseconds / 100 % 60, 2, 10, QLatin1Char('0'))
        .arg(centiseconds % 100, 2, 10, QLatin1Char('0'));
}

enum class AssClip { Empty, Written, Error };

/* Keep Script Info, styles, event fields and override tags. The only
 * fields that change are the start and end of each kept dialogue. */
static AssClip clipAss(const QString &input, const QString &output, double start, double end,
                      bool &timedCueAtStart, bool &timingUnchecked)
{
    QFile in(input);
    if (!in.open(QIODevice::ReadOnly))
        return AssClip::Error;

    QStringList lines;
    bool events = false;
    int keep = 0;
    qsizetype startCol = -1, endCol = -1;
    const auto format = subtitleTimeFormat();
    const QRegularExpression timedTag(QStringLiteral(R"(\\(?:k[of]?\d|kt\d|t\(|move\(|fad(?:e)?\())"),
                                      QRegularExpression::CaseInsensitiveOption);
    const auto script = QString::fromUtf8(in.readAll()).split(QLatin1Char('\n'));
    for (QString line : script)
    {
        if (line.endsWith(QLatin1Char('\r')))
            line.chop(1);
        if (line.startsWith(QLatin1Char('[')))
            events = line.trimmed().compare(QLatin1String("[Events]"), Qt::CaseInsensitive) == 0;
        if (events && line.startsWith(QLatin1String("Format:"), Qt::CaseInsensitive))
        {
            const auto columns = line.mid(7).split(QLatin1Char(','));
            startCol = endCol = -1;
            for (qsizetype i = 0; i < columns.size(); ++i)
            {
                const QString name = columns.at(i).trimmed();
                if (name.compare(QLatin1String("Start"), Qt::CaseInsensitive) == 0)
                    startCol = i;
                if (name.compare(QLatin1String("End"), Qt::CaseInsensitive) == 0)
                    endCol = i;
            }
        }
        if (!events || !line.startsWith(QLatin1String("Dialogue:"), Qt::CaseInsensitive))
        {
            lines.append(line);
            continue;
        }

        auto fields = line.mid(9).split(QLatin1Char(','));
        if (startCol < 0 || endCol < 0 || fields.size() <= std::max(startCol, endCol))
            return AssClip::Error;
        const double cueStart = srtTime(QStringView(fields.at(startCol)), format);
        const double cueEnd = srtTime(QStringView(fields.at(endCol)), format);
        if (cueStart < 0. || cueEnd < cueStart)
            return AssClip::Error;
        const double from = std::max(start, cueStart) - start;
        const double to = std::min(end, cueEnd) - start;
        if (to <= from)
            continue;
        // ASS uses centiseconds. Round toward the kept interval, so the
        // last cue cannot run past the end of the clip.
        const qint64 fromCs = std::ceil(from * 100. - 1e-7);
        const qint64 toCs = std::floor(to * 100. + 1e-7);
        if (toCs <= fromCs)
            continue;
        if (cueStart < start && line.contains(timedTag))
            timedCueAtStart = true;
        if (start > clipSubtitleSeekPreroll && subtitleCueAtSeekEdge(cueStart, cueEnd, start))
            timingUnchecked = true;
        fields[startCol] = assStamp(fromCs);
        fields[endCol] = assStamp(toCs);
        lines.append(QStringLiteral("Dialogue:") + fields.join(QLatin1Char(',')));
        ++keep;
    }
    if (!keep)
        return AssClip::Empty;
    QFile out(output);
    const QByteArray data = lines.join(QLatin1Char('\n')).toUtf8();
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)
     || out.write(data) != data.size() || !out.flush())
        return AssClip::Error;
    return AssClip::Written;
}

static QString pictureSubtitlesOmittedNote()
{
    return qtr("Picture subtitles were left out of the clip.");
}

struct ClipSubtitles
{
    QStringList inputs;   /* -i of each clipped track */
    QStringList maps;     /* -map and -c:s of each */
    QString note;         /* what could not be kept */
    bool timingUnchecked = false;
};

/* The text subtitles of the range as separate ASS or SRT inputs, cut by
 * Terrikon: ffmpeg's own seeking drops a cue begun before the start and
 * lets the last one lengthen the clip. Picture subtitles cannot be cut
 * this way and are left out. Reads the file up to the end of the range. */
static ClipSubtitles prepareClipSubtitles(const QString &input, double start, double end,
                                          bool mp4, const QDir &stage, int firstInput,
                                          const std::atomic_bool *cancelled)
{
    ClipSubtitles result;
    const auto isCancelled = [cancelled] { return cancelled && *cancelled; };
    if (isCancelled())
        return result;
    const auto tracks = subtitleTracks(input, cancelled);
    if (isCancelled())
        return result;
    if (!tracks)
    {
        result.note = qtr("The subtitles could not be read and were left out.");
        return result;
    }
    QList<int> text;
    int pictures = 0;
    for (int i = 0; i < tracks->size(); ++i)
    {
        if (isTextSubtitle(tracks->at(i).codec))
            text << i;
        else
            ++pictures;
    }
    if (pictures > 0)
        result.note = pictureSubtitlesOmittedNote();
    if (text.isEmpty())
        return result;

    const auto isAss = [&tracks](int track) {
        const QString &codec = tracks->at(track).codec;
        return codec == QLatin1String("ass") || codec == QLatin1String("ssa");
    };
    const auto keepAss = [mp4, &isAss](int track) { return !mp4 && isAss(track); };
    const auto trackFile = [&stage, &keepAss](int track, bool clipped) {
        return stage.filePath(QStringLiteral("subtitles-%1%2.%3").arg(track)
            .arg(clipped ? QStringLiteral("-clip") : QString(),
                 keepAss(track) ? QStringLiteral("ass") : QStringLiteral("srt")));
    };
    const auto appendNote = [&result](const QString &note) {
        if (!result.note.isEmpty())
            result.note += QLatin1Char(' ');
        result.note += note;
    };

    const double seek = std::max(0., start - clipSubtitleSeekPreroll);
    QStringList args = { QStringLiteral("-hide_banner"), QStringLiteral("-nostdin"), QStringLiteral("-y"),
                         QStringLiteral("-loglevel"), QStringLiteral("error") };
    // Keep the original media timeline (relative to its start), including
    // when the first video/subtitle timestamp is not zero.
    if (seek > 0.)
        args << QStringLiteral("-copyts") << QStringLiteral("-start_at_zero")
             << QStringLiteral("-ss") << QString::number(seek, 'f', 6);
    args << QStringLiteral("-i") << input;
    for (const int track : text)
        args << QStringLiteral("-map") << QStringLiteral("0:s:%1").arg(track)
             << QStringLiteral("-c:s") << (keepAss(track) ? QStringLiteral("copy") : QStringLiteral("srt"))
             << QStringLiteral("-to") << QString::number(end, 'f', 3)
             << QStringLiteral("-f") << (keepAss(track) ? QStringLiteral("ass") : QStringLiteral("srt"))
             << trackFile(track, false);
    if (isCancelled())
        return result;
    QProcess process;
    process.setStandardOutputFile(QProcess::nullDevice());
    startMediaHelper(process, findTool(QStringLiteral("ffmpeg")), args);
    /* A cancelled export stops the subtitle read without waiting for EOF. */
    QElapsedTimer reading;
    reading.start();
    bool done = false;
    while (!(done = process.waitForFinished(200)) && process.state() != QProcess::NotRunning
           && reading.elapsed() < 180000 && !isCancelled()
           && !mediaHelperStopRequested(process))
        ;
    if (!done || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
    {
        killMediaHelper(&process);
        process.waitForFinished(1000);
        if (!isCancelled())
            result.note = qtr("The subtitles could not be read and were left out.");
        return result;
    }
    if (isCancelled())
        return result;
    bool keptAss = false, flattenedAss = false, timedCueAtStart = false, unreadableAss = false;
    for (const int track : text)
    {
        if (isCancelled())
            return {};
        const QString clipped = trackFile(track, true);
        if (keepAss(track))
        {
            bool timed = false;
            const auto state = clipAss(trackFile(track, false), clipped, start, end,
                                       timed, result.timingUnchecked);
            if (state != AssClip::Written)
            {
                unreadableAss |= state == AssClip::Error;
                continue;
            }
            keptAss = true;
            timedCueAtStart |= timed;
        }
        else
        {
            /* A track with nothing said in the range is left out: ffmpeg
             * refuses an empty SRT file, and the whole clip with it. */
            const auto sourceCues = readSrt(trackFile(track, false));
            if (seek > 0. && std::any_of(sourceCues.cbegin(), sourceCues.cend(), [start](const SubtitleCue &cue) {
                return subtitleCueAtSeekEdge(cue.start, cue.end, start);
            }))
                result.timingUnchecked = true;
            const auto cues = clipCues(sourceCues, start, end);
            if (cues.isEmpty() || !writeSrt(clipped, cues))
                continue;
            flattenedAss |= isAss(track);
        }
        const qsizetype kept = result.inputs.size() / 2;
        const SubtitleTrack &source = tracks->at(track);
        result.maps << QStringLiteral("-map") << QStringLiteral("%1:s:0").arg(firstInput + kept)
                    << QStringLiteral("-c:s:%1").arg(kept)
                    << (mp4 ? QStringLiteral("mov_text") : keepAss(track) ? QStringLiteral("copy")
                                                                          : QStringLiteral("srt"))
                    /* The new input has none of the track's own tags */
                    << QStringLiteral("-metadata:s:s:%1").arg(kept)
                    << QStringLiteral("language=%1").arg(source.language.isEmpty() ? QStringLiteral("und")
                                                                                   : source.language)
                    << QStringLiteral("-metadata:s:s:%1").arg(kept)
                    << QStringLiteral("title=%1").arg(source.title);
        /* MP4 keeps a track's name as its handler name */
        if (mp4 && !source.title.isEmpty())
            result.maps << QStringLiteral("-metadata:s:s:%1").arg(kept)
                        << QStringLiteral("handler_name=%1").arg(source.title);
        QStringList disposition;
        if (source.isDefault)
            disposition << QStringLiteral("default");
        if (source.forced)
            disposition << QStringLiteral("forced");
        result.maps << QStringLiteral("-disposition:s:%1").arg(kept)
                    << (disposition.isEmpty() ? QStringLiteral("0") : disposition.join(QLatin1Char('+')));
        result.inputs << QStringLiteral("-i") << clipped;
    }
    if (keptAss)
        result.maps << QStringLiteral("-map") << QStringLiteral("0:t?")
                    << QStringLiteral("-c:t") << QStringLiteral("copy");
    if (unreadableAss)
        appendNote(qtr("Some styled subtitles could not be read and were left out."));
    if (flattenedAss)
        appendNote(qtr("MP4 does not keep ASS subtitle styling. Use MKV to keep it."));
    if (timedCueAtStart)
        appendNote(qtr("Subtitle animations that began before the cut may restart in the clip."));
    return result;
}

/* The software encoder used for a codec, empty when the ffmpeg found has
 * none. Hardware ones are left out: whether they work depends on the
 * graphics card, not on the build. */
static QString videoEncoder(const QString &codec, const QStringList &encoders)
{
    const QStringList wanted = codec == QLatin1String("av1")
        ? QStringList{ QStringLiteral("libsvtav1"), QStringLiteral("libaom-av1") }
        : codec == QLatin1String("hevc") ? QStringList{ QStringLiteral("libx265") }
                                         : QStringList{ QStringLiteral("libx264") };
    for (const QString &name : wanted)
        if (encoders.contains(name))
            return name;
    /* Asking failed: try the usual one rather than nothing */
    return encoders.isEmpty() ? wanted.first() : QString();
}

void showMediaTasksBusy()
{
    if (auto *errors = DialogErrorModel::getInstance())
        errors->pushError(mediaTasksBusyText(), {});
}

namespace {

/* What writableSoon() knows and is waiting for; shared with its threads,
 * which may outlive everything else here */
struct WritableState
{
    struct Answer { bool writable; qint64 at; };
    QMutex lock;
    QWaitCondition answered;
    QElapsedTimer clock;
    QHash<QString, Answer> known;
    QHash<QString, QString> asked;
    WritableState() { clock.start(); }
};

/* "W:" or "//host/share": what stops answering as a whole */
QString driveOf(const QString &path)
{
    const QString clean = QDir::fromNativeSeparators(path);
    if (clean.startsWith(QLatin1String("//")))
    {
        const qsizetype host = clean.indexOf(QLatin1Char('/'), 2);
        const qsizetype share = host < 0 ? -1 : clean.indexOf(QLatin1Char('/'), host + 1);
        return (share < 0 ? clean : clean.left(share)).toLower();
    }
    return clean.left(2).toLower();
}

}

bool writableSoon(const QString &file, const QString &folder)
{
    /* a drive that is there answers in well under this */
    static const int WAIT_MS = 150;
    /* an answer is used for this long: rights change seldom, and a menu is
     * built from several questions in a row */
    static const int FRESH_MS = 5000;
    static const std::shared_ptr<WritableState> state = std::make_shared<WritableState>();

    const QString drive = driveOf(file);
    QMutexLocker locker(&state->lock);
    const qint64 now = state->clock.elapsed();
    const auto known = state->known.constFind(file);
    if (known != state->known.constEnd() && now - known->at < FRESH_MS)
        return known->writable;
    if (state->asked.contains(file))
        return false;
    /* a drive that keeps a question waiting is not asked more: each
     * question is a thread that stays for as long as Windows tries */
    for (const auto &busyDrive : std::as_const(state->asked))
        if (busyDrive == drive)
            return false;

    state->asked.insert(file, drive);
    if (!launchMediaTask(MediaTaskLane::Background, [s = state, file, folder] {
        const bool writable = (QFile::permissions(file) & QFileDevice::WriteUser)
                           && (QFile::permissions(folder) & QFileDevice::WriteUser);
        QMutexLocker locker(&s->lock);
        if (s->known.size() >= 1024)
            s->known.clear();
        s->known.insert(file, { writable, s->clock.elapsed() });
        s->asked.remove(file);
        s->answered.wakeAll();
    }))
    {
        state->asked.remove(file);
        return false;
    }

    const QDeadlineTimer deadline(WAIT_MS);
    while (state->asked.contains(file))
        if (!state->answered.wait(&state->lock, deadline))
            return false;
    return state->known.value(file).writable;
}

static QString previewProfileRoot()
{
    char *base = config_GetUserDir(VLC_CACHE_DIR);
    const QString root = base ? QString::fromUtf8(base) : QString();
    free(base);
    return root;
}

static QString previewCacheRoot()
{
    const QString profile = previewProfileRoot();
    return profile.isEmpty() ? QString() : QDir(profile).filePath(QStringLiteral("preview-cache-v3"));
}

PreviewCacheClearResult clearPreviewCache()
{
    const QString root = previewCacheRoot();
    if (!PreviewCacheGeneration::rotate(root))
        return PreviewCacheClearResult::Failed;
    // Rotation succeeds logically immediately. Live readers retain their
    // old generation until it can be collected on a later cache access.
    const auto modern = PreviewCacheGeneration::collectStatus(root);
    const bool legacy = legacy_preview_cache::clear(previewProfileRoot());
    using Cleanup = PreviewCacheGeneration::CleanupStatus;
    if (modern == Cleanup::Failed)
        return PreviewCacheClearResult::Failed;
    if (!legacy || modern == Cleanup::Incomplete)
        return PreviewCacheClearResult::Incomplete;
    if (modern == Cleanup::Deferred)
        return PreviewCacheClearResult::Deferred;
    return PreviewCacheClearResult::Complete;
}

struct PreviewCacheLocation {
    QString directory;
    std::shared_ptr<void> lifetime;
};

// No persistent fallback in the system temporary directory. Thumbnails still
// work with a private, automatically removed scratch directory if needed.
static PreviewCacheLocation cacheDirFor(const QString &mediaPath, const QString &kind,
                                        bool needsFiles = false)
{
    const QFileInfo info(mediaPath);
    const QByteArray key = info.absoluteFilePath().toUtf8() + '|'
                         + QByteArray::number(info.size()) + '|'
                         + QByteArray::number(info.lastModified().toMSecsSinceEpoch());
    const QString hash = QString::fromLatin1(
        QCryptographicHash::hash(key, QCryptographicHash::Sha1).toHex().left(16));

    const QString root = previewCacheRoot();
    PreviewCacheGeneration::prune(root, kind, hash);
    auto generation = PreviewCacheGeneration::acquire(root);
    if (generation)
    {
        PreviewCacheGeneration::collect(root);
        const QString kindPath = QDir(generation->path()).filePath(kind);
        const QString dir = QDir(kindPath).filePath(hash);
        const QFileInfo kindInfo(kindPath), entryInfo(dir);
        const bool existing = entryInfo.isDir();
        if (!kindInfo.isSymLink() && !kindInfo.isJunction() &&
            !entryInfo.isSymLink() && !entryInfo.isJunction() && QDir().mkpath(dir))
        {
            if (existing)
                PreviewCacheGeneration::touch(dir);
            return {dir, std::move(generation)};
        }
    }
    if (needsFiles)
    {
        auto scratch = std::make_shared<QTemporaryDir>();
        if (scratch->isValid())
            return {scratch->path(), std::move(scratch)};
    }
    return {};
}

static QString seconds(double value)
{
    return QString::number(value, 'f', 3);
}

// ClipExporter

ClipExporter::ClipExporter(QObject *parent, bool lazy)
    : QObject(parent)
    , m_smartPoll(this)
    , m_probeCache(std::make_shared<ClipProbeCache>())
{
    m_smartPoll.setInterval(150);
    connect(&m_smartPoll, &QTimer::timeout, this, [this] {
        updateProgress(m_smart->progress.load());
    });
    if (auto *components = Components::instance())
        connect(components, &Components::changed, this, [this, components](const QString &id) {
            if (m_prepared && id == QLatin1String("ffmpeg") && !components->busy(id))
                refreshEncoders();
        });
    if (!lazy)
        prepare();
    else
        QTimer::singleShot(0, this, &ClipExporter::pruneOldClipboardClips);
}

QString clipboardClipRoot()
{
    char *base = config_GetUserDir(VLC_CACHE_DIR);
    const QString cache = base ? QString::fromUtf8(base) : QString{};
    free(base);
    return cache.isEmpty() ? QString{} : QDir(cache).filePath(QStringLiteral("clipboard-clips-v1"));
}

void ClipExporter::pruneOldClipboardClips()
{
    const auto root = clipboardClipRoot();
    auto *clipboard = QGuiApplication::clipboard();
    QList<QUrl> protectedUrls;
    if (const auto *mime = clipboard->mimeData())
        protectedUrls = mime->urls();
    if (clipboard->supportsSelection())
        if (const auto *mime = clipboard->mimeData(QClipboard::Selection))
            protectedUrls.append(mime->urls());
    offThread(this, [root, protectedUrls] {
        return terrikon::pruneClipboardClips(root, protectedUrls);
    }, [](int) {}, MediaTaskLane::Background);
}

void ClipExporter::prepare()
{
    // Reopening the panel is an explicit opportunity to retry a file
    // that was missing, empty or temporarily inaccessible.
    const auto failed = m_sourceSizes.find(m_sourceLookup);
    if (failed != m_sourceSizes.end() && failed->size == 0)
    {
        m_sourceSizes.erase(failed);
        ++m_sourceRevision;
        const QPointer<ClipExporter> guard(this);
        emit sourceChanged();
        if (!guard)
            return;
    }
    if (!std::exchange(m_prepared, true) || (!m_encoderPending && m_encoders.isEmpty()))
        refreshEncoders();
}

void ClipExporter::refreshEncoders(bool retry)
{
    const quint64 request = ++m_encoderRequest;
    if (m_encoderCancelled)
        *m_encoderCancelled = true;
    const auto cancelled = m_encoderCancelled = std::make_shared<std::atomic_bool>(false);
    m_encoderPending = true;
    const auto complete = [this, request, retry](const QStringList &encoders) {
        if (request != m_encoderRequest)
            return;
        m_encoderPending = false;
        // A transient launch/probe failure is not a permanent capability.
        // Give each explicit refresh one delayed retry, not a polling loop.
        if (encoders.isEmpty() && retry)
            QTimer::singleShot(1500, this, [this, request] {
                if (request == m_encoderRequest && !m_encoderPending && m_encoders.isEmpty())
                    refreshEncoders(false);
            });
        if (m_encoders == encoders)
            return;
        m_encoders = encoders;
        ++m_encoderRevision;
        emit encodersChanged();
    };
    offThreadLatest(this, MediaTaskScope::EncoderProbe,
                     [cache = m_probeCache, cancelled] { return probeEncoders(*cache, cancelled.get()); }, complete,
                     MediaTaskLane::Background, [this, request] { return request == m_encoderRequest; },
                     [complete] { complete({}); });
}

ClipExporter::~ClipExporter()
{
    resetSaveAs();
    stopMeasuring();
    if (m_encoderCancelled)
        *m_encoderCancelled = true;
    if (m_smart)
        m_smart->cancelled = true;
    /* A plan still reading in the background stops at once */
    if (m_planCancelled)
        *m_planCancelled = true;
    if (m_process)
    {
        m_process->disconnect(this);
        GuiMediaProcess::stop({m_process});
    }
}

static bool validClipRange(double start, double end)
{
    // Clip bounds are in seconds. Keep the integer timestamp and FFmpeg
    // microsecond representation in range as well as rejecting NaN.
    return std::isfinite(start) && std::isfinite(end)
        && start >= 0. && end > start && end <= 1e11;
}

ClipExporter::Plan ClipExporter::plan(const QVariantMap &params, const QString &passLogPrefix,
                                       std::shared_ptr<std::atomic_bool> cancelled, bool requireMatroska,
                                       PlanUse use, std::shared_ptr<ClipProbeCache> cache)
{
    Plan p;
    if (!cache)
        cache = std::make_shared<ClipProbeCache>();
    if (cancelled && *cancelled)
    {
        p.error = qtr("Cancelled.");
        return p;
    }

    QString input = params.value(QStringLiteral("input")).toString();
    /* The player hands out URLs; a plain Windows path is not one (its drive
     * letter would parse as a scheme, but not as a local file URL) */
    if (const QUrl url(input); url.isLocalFile())
        input = url.toLocalFile();
    const double start = params.value(QStringLiteral("start")).toDouble();
    const double end = params.value(QStringLiteral("end")).toDouble();
    const double length = end - start;
    p.input = input;
    if (input.isEmpty() || !QFileInfo(input).isFile())
    {
        p.error = qtr("The source video was not found. It may have been moved or renamed.");
        return p;
    }
    if (!validClipRange(start, end))
    {
        p.error = qtr("Check the start and the end of the clip.");
        return p;
    }

    const QString preset = params.value(QStringLiteral("preset"), QStringLiteral("copy")).toString();
    const bool vertical = params.value(QStringLiteral("vertical")).toBool();
    const bool sizeLimited = preset == QLatin1String("size");
    const bool sizeAudio = sizeLimited || use == PlanUse::SizeSample;
    const bool sample = use == PlanUse::QualitySample || use == PlanUse::SizeSample;
    const bool merge = params.value(QStringLiteral("merge")).toBool();
    const bool smart = preset == QLatin1String("copy") && !vertical;
    const bool copyVideo = !vertical && (smart || preset == QLatin1String("keyframe"));
    /* "h264", "hevc" or "av1" when re-encoding */
    const QString codec = params.value(QStringLiteral("codec"), QStringLiteral("h264")).toString();
    const bool hevc = codec == QLatin1String("hevc");
    const bool av1 = codec == QLatin1String("av1");

    struct Track { int index; double volume; };
    QVector<Track> tracks;
    /* The player's boost: the Windows output takes the volume cubed, past
     * 100% as a gain on every track (mmdevice) */
    const QVariantList trackList = params.value(QStringLiteral("tracks")).toList();
    const double requestedBoost = params.value(QStringLiteral("boost"), 1.).toDouble();
    if (!std::isfinite(requestedBoost))
    {
        p.error = qtr("The volume of the clip is not valid. Set it again.");
        return p;
    }
    const double boost = trackList.isEmpty() ? 1. : std::clamp(requestedBoost, 1., 2.);
    const double boostGain = boost * boost * boost;
    bool audioChanged = boostGain > 1.001;
    QList<int> selectedAudio;
    for (const QVariant &value : trackList)
    {
        const QVariantMap track = value.toMap();
        if (!track.value(QStringLiteral("enabled"), true).toBool())
            continue;
        bool ok = false;
        const int index = track.value(QStringLiteral("index")).toInt(&ok);
        const double rawVolume = track.value(QStringLiteral("volume"), 1.).toDouble();
        if (!ok || index < 0 || selectedAudio.contains(index) || !std::isfinite(rawVolume))
        {
            p.error = qtr("A selected audio track is not in the file. Choose the tracks again.");
            return p;
        }
        selectedAudio.push_back(index);
        const double volume = std::clamp(rawVolume, 0., 2.) * boostGain;
        if (std::abs(volume - 1.) > 0.001)
            audioChanged = true;
        tracks.push_back({ index, volume });
    }
    if (merge && tracks.size() > 1)
        audioChanged = true;

    /* Without a track list every audio track is kept as is; their count is
     * unknown here, so plan for two (the usual game + microphone) */
    const bool allAudio = trackList.isEmpty();
    const int outputTracks = allAudio ? 2 : (merge && tracks.size() > 1) ? 1 : tracks.size();

    /* Several audio tracks need Matroska; one fits MP4, which chat apps
     * play inline, unless copied streams are ones MP4 does not take (VP8,
     * Vorbis, PCM...) */
    const bool audioCopied = !smart && !audioChanged && !sizeAudio && outputTracks > 0;
    QString output = params.value(QStringLiteral("output")).toString();
    QString extension = QFileInfo(output).suffix().toLower();
    p.automaticContainer = extension.isEmpty();
    bool mp4Capable = !requireMatroska && extension != QLatin1String("mkv")
        && (extension == QLatin1String("mp4") || outputTracks <= 1)
        && fitsMp4(*cache, input, copyVideo && !smart, audioCopied, allAudio, selectedAudio, cancelled.get());
    QList<SubtitleOverlap> overlaps;
    std::optional<qint64> subtitleCheckedThroughUs;
    if (mp4Capable && !vertical && !sizeLimited && !sample)
    {
        auto examined = subtitleOverlaps(input, start, end, cancelled.get());
        if (cancelled && *cancelled)
        {
            p.error = qtr("Cancelled.");
            return p;
        }
        if (examined)
        {
            overlaps = std::move(examined->overlaps);
            subtitleCheckedThroughUs = examined->checkedThroughUs;
        }
        const auto firstUs = std::llround(start * 1e6);
        const auto afterUs = std::llround(end * 1e6);
        const bool overlap = std::any_of(overlaps.cbegin(), overlaps.cend(),
            [&](const auto &span) { return span.intersects(firstUs, afterUs); });
        if (overlap)
        {
            mp4Capable = false;
            if (extension == QLatin1String("mp4"))
            {
                p.error = overlappingSubtitlesError();
                return p;
            }
        }
        else if (!examined || examined->incomplete)
            p.note = uncheckedSubtitleTimingNote();
    }
    if (cancelled && *cancelled)
    {
        p.error = qtr("Cancelled.");
        return p;
    }
    if (extension.isEmpty())
    {
        extension = mp4Capable ? QStringLiteral("mp4") : QStringLiteral("mkv");
        if (!output.isEmpty())
            output += QLatin1Char('.') + extension;
    }
    else if ((extension == QLatin1String("mp4") && !mp4Capable)
            || (extension != QLatin1String("mp4") && extension != QLatin1String("mkv")))
    {
        p.error = qtr("The selected format cannot contain this clip. Use an MKV file.");
        return p;
    }
    if (output.isEmpty())
    {
        const QFileInfo source(input);
        /* A clip made only to be pasted somewhere goes to a temporary
         * folder, not next to the recording */
        QDir folder = source.dir();
        if (params.value(QStringLiteral("temporary")).toBool())
        {
            if (use == PlanUse::Export && params.value(QStringLiteral("copyToClipboard")).toBool())
            {
                p.clipboardDirectory = createClipboardClipDirectory(clipboardClipRoot());
                if (!p.clipboardDirectory)
                {
                    p.error = qtr("Could not create a temporary folder for the clip.");
                    return p;
                }
                folder = QDir(p.clipboardDirectory->path());
            }
            else
                folder = QDir(QDir::temp().filePath(QStringLiteral("terrikon-clips")));
        }
        QDir().mkpath(folder.absolutePath());
        const qint64 s = qint64(start);
        const QString stamp = QStringLiteral("%1-%2-%3")
            .arg(s / 3600, 2, 10, QLatin1Char('0'))
            .arg(s / 60 % 60, 2, 10, QLatin1Char('0'))
            .arg(s % 60, 2, 10, QLatin1Char('0'));
        const QString base = folder.filePath(source.completeBaseName()
                                             + QStringLiteral("_clip_") + stamp);
        output = base + QLatin1Char('.') + extension;
        for (int i = 2; QFileInfo::exists(output); ++i)
            output = base + QStringLiteral("_%1.").arg(i) + extension;
    }
    p.output = output;

    /* Making the clip over its own source would destroy it */
    {
        const QString a = QFileInfo(input).canonicalFilePath();
        const QString b = QFileInfo(output).canonicalFilePath();
#ifdef _WIN32
        const Qt::CaseSensitivity cs = Qt::CaseInsensitive;
#else
        const Qt::CaseSensitivity cs = Qt::CaseSensitive;
#endif
        if (!b.isEmpty() && a.compare(b, cs) == 0)
        {
            p.error = qtr("The clip cannot replace the video it is made from. Choose another name.");
            return p;
        }
    }
    if (use == PlanUse::Suggestion)
        return p;
    if (!passLogPrefix.isEmpty())
    {
        /* Encoding only. A private directory on the output volume
         * owns every intermediate file, including an abandoned plan. */
        const QFileInfo out(output);
        p.staging = makeClipStage(out.dir().filePath(QStringLiteral(".terrikon-clip-XXXXXX")));
        if (!p.staging->isValid())
        {
            p.error = qtr("Could not create a temporary folder for the clip.");
            return p;
        }
        p.part = p.staging->filePath(QStringLiteral("clip.") + out.suffix());
    }

    if (smart)
    {
        SmartClip clip{input, p.part, findTool(QStringLiteral("ffmpeg")), start, end,
                       extension == QLatin1String("mp4"), allAudio, merge, {}, std::move(overlaps),
                       subtitleCheckedThroughUs};
        for (const auto &track : tracks)
            clip.tracks.append({track.index, track.volume});
        p.smart = std::move(clip);
        return p;
    }

    const QString encoder = copyVideo ? QString() : videoEncoder(codec, probeEncoders(*cache, cancelled.get()));
    if (!copyVideo && encoder.isEmpty())
    {
        p.error = qtr("This FFmpeg has no encoder for the chosen codec. Choose another codec.");
        return p;
    }

    const bool encodeAudio = audioChanged || sizeAudio;
    QList<int> rates;
    if (encodeAudio && (allAudio || !selectedAudio.isEmpty()))
    {
        const auto channels = probeAudioChannels(input, cancelled.get());
        if (!channels)
        {
            p.error = cancelled && *cancelled ? qtr("Cancelled.")
                    : qtr("Could not read the sound of the video. Check that the file is not damaged.");
            return p;
        }
        if (std::any_of(selectedAudio.cbegin(), selectedAudio.cend(),
                        [&](int index) { return index >= channels->size(); }))
        {
            p.error = qtr("A selected audio track is not in the file. Choose the tracks again.");
            return p;
        }
        rates = audioRates(*channels, selectedAudio, allAudio, merge, sizeAudio);
    }
    int videoKbps = 0;
    if (sizeLimited)
    {
        /* Aim a little below the limit: the container adds some. The rate
         * is held under videoKbps over any second, so a second's worth of
         * buffer is the most the whole clip can go over */
        const double target = params.value(QStringLiteral("targetBytes"),
                                           20. * 1024 * 1024).toDouble() * 0.95;
        const double rateScale = params.value(QStringLiteral("rateScale"), 1.).toDouble();
        if (!std::isfinite(target) || target <= 0. || target > 1e12 || !std::isfinite(rateScale))
        {
            p.error = qtr("The size limit is not valid. Enter another one.");
            return p;
        }
        const double otherKbps = std::accumulate(rates.cbegin(), rates.cend(), 30);
        const double rate = (target * 8. / 1000. - otherKbps * length) / (length + 1.);
        videoKbps = int(std::clamp(rate, 0., 1000000.));
        /* A second try after the first came out too big */
        videoKbps = int(videoKbps * std::clamp(rateScale, .3, 1.));
        if (videoKbps < 150)
        {
            p.error = qtr("The clip is too long for this file size. Choose a larger size or a shorter part.");
            return p;
        }
    }

    QStringList videoFilters;
    if (vertical)
    {
        const double cropX = std::clamp(params.value(QStringLiteral("cropX"), 0.5).toDouble(), 0., 1.);
        const double cropY = std::clamp(params.value(QStringLiteral("cropY"), 0.5).toDouble(), 0., 1.);
        const double zoom = std::clamp(params.value(QStringLiteral("cropZoom"), 1.).toDouble(), 1., 4.);
        /* A 9:16 window, as large as fits at zoom 1 (full height, or full
         * width of a source narrower than 9:16), smaller when zoomed in,
         * placed by cropX/cropY within what is left around it. Anamorphic
         * sources are made square-pixel first, so 9:16 is what is seen. */
        const QString w = QStringLiteral("min(iw\\,ih*9/16)/%1").arg(zoom, 0, 'f', 3);
        const QString h = QStringLiteral("min(iw\\,ih*9/16)*16/9/%1").arg(zoom, 0, 'f', 3);
        videoFilters << QStringLiteral("scale=trunc(iw*sar/2)*2:ih,setsar=1")
                     << QStringLiteral("crop=%1:%2:(iw-%1)*%3:(ih-%2)*%4")
                            .arg(w, h).arg(cropX, 0, 'f', 3).arg(cropY, 0, 'f', 3)
                     << ((sizeLimited && videoKbps < 2500) ? QStringLiteral("scale=720:1280")
                                                          : QStringLiteral("scale=1080:1920"));
    }
    else if (sizeLimited)
    {
        /* Lower the resolution rather than starving the encoder */
        videoFilters << (videoKbps < 600  ? QStringLiteral("scale=-2:'min(ih,480)'")
                       : videoKbps < 1200 ? QStringLiteral("scale=-2:'min(ih,720)'")
                                          : QStringLiteral("scale=-2:'min(ih,1080)'"));
    }

    const QStringList head = {
        QStringLiteral("-hide_banner"), QStringLiteral("-nostdin"), QStringLiteral("-n"),
        QStringLiteral("-loglevel"), QStringLiteral("error"),
        QStringLiteral("-progress"), QStringLiteral("pipe:1"), QStringLiteral("-nostats"),
        QStringLiteral("-ss"), seconds(start), QStringLiteral("-i"), input,
    };

    QStringList video = { QStringLiteral("-map"), QStringLiteral("0:V:0?") };
    if (!videoFilters.isEmpty())
        video << QStringLiteral("-vf") << videoFilters.join(QLatin1Char(','));
    if (copyVideo)
        video << QStringLiteral("-c:v") << QStringLiteral("copy")
              << QStringLiteral("-avoid_negative_ts") << QStringLiteral("make_zero");
    else
    {
        /* Similar visual quality at each codec's own scale */
        const QString crf = av1 ? QStringLiteral("32") : hevc ? QStringLiteral("24")
                                                              : QStringLiteral("20");
        const bool aom = encoder == QLatin1String("libaom-av1");
        video << QStringLiteral("-c:v") << encoder;
        if (encoder == QLatin1String("libsvtav1"))
            video << QStringLiteral("-preset") << QStringLiteral("8");
        else if (aom)
            video << QStringLiteral("-cpu-used") << QStringLiteral("6")
                  << QStringLiteral("-row-mt") << QStringLiteral("1");
        else
            video << QStringLiteral("-preset") << (hevc ? QStringLiteral("fast")
                                                        : QStringLiteral("veryfast"));
        /* players on Apple systems want this tag in MP4 */
        if (hevc)
            video << QStringLiteral("-tag:v") << QStringLiteral("hvc1");

        /* With a size limit: a clip that fits at full quality keeps it,
         * held under the rate the limit allows, and is not blown up to the
         * limit; one that does not fit (measured beforehand) gets the whole
         * rate the limit allows, which a quality ceiling would leave half
         * unused */
        const double bestBytes = params.value(QStringLiteral("bestBytes")).toDouble();
        const double targetBytes = params.value(QStringLiteral("targetBytes"), 20. * 1024 * 1024).toDouble();
        const bool squeeze = sizeLimited && bestBytes > targetBytes * 0.75;
        if (squeeze)
            video << QStringLiteral("-b:v") << QStringLiteral("%1k").arg(videoKbps)
                  << QStringLiteral("-maxrate") << QStringLiteral("%1k").arg(videoKbps * 4 / 3)
                  << QStringLiteral("-bufsize") << QStringLiteral("%1k").arg(videoKbps * 2);
        else
        {
            video << QStringLiteral("-crf") << crf;
            if (aom)
                /* libaom: the rate is a ceiling under -crf, 0 for none */
                video << QStringLiteral("-b:v") << (sizeLimited ? QStringLiteral("%1k").arg(videoKbps)
                                                                : QStringLiteral("0"));
            else if (sizeLimited)
                video << QStringLiteral("-maxrate") << QStringLiteral("%1k").arg(videoKbps)
                      << QStringLiteral("-bufsize") << QStringLiteral("%1k").arg(videoKbps);
        }
        video << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p");
    }

    QStringList audio;
    QStringList graph;
    if (audioChanged)
    {
        QString labels;
        for (int i = 0; i < tracks.size(); ++i)
        {
            graph << QStringLiteral("[0:a:%1]volume=%2[a%3]")
                         .arg(tracks[i].index).arg(tracks[i].volume, 0, 'f', 3).arg(i);
            labels += QStringLiteral("[a%1]").arg(i);
        }
        if (merge && tracks.size() > 1)
        {
            /* normalize=0 keeps each track at the volume asked for; the
             * limiter catches the peaks the sum can then reach */
            graph << labels + QStringLiteral("amix=inputs=%1:normalize=0:duration=longest,"
                                             "alimiter=limit=0.95[aout]").arg(tracks.size());
            audio << QStringLiteral("-map") << QStringLiteral("[aout]");
        }
        else
        {
            for (int i = 0; i < tracks.size(); ++i)
                audio << QStringLiteral("-map") << QStringLiteral("[a%1]").arg(i);
        }
    }
    else if (allAudio)
        audio << QStringLiteral("-map") << QStringLiteral("0:a?");
    else
        for (const Track &track : tracks)
            audio << QStringLiteral("-map") << QStringLiteral("0:a:%1").arg(track.index);

    if (encodeAudio)
        audio << clipAacOptions(rates);
    else
        audio << QStringLiteral("-c:a") << QStringLiteral("copy");

    if (!graph.isEmpty())
        audio = QStringList{ QStringLiteral("-filter_complex"), graph.join(QLatin1Char(';')) } + audio;

    /* The subtitles go along, as in an exact cut, unless the clip is made
     * to be shared (vertical, or held to a size); not for a plan that
     * only names the file */
    ClipSubtitles subtitles;
    if (!vertical && !sizeLimited && p.staging)
    {
        subtitles = prepareClipSubtitles(input, start, end, extension == QLatin1String("mp4"),
                                         QDir(p.staging->path()), 1, cancelled.get());
        if (cancelled && *cancelled)
        {
            p.error = qtr("Cancelled.");
            return p;
        }
        appendClipNote(p.note, subtitles.note);
        if (subtitles.timingUnchecked)
            noteUncheckedSubtitleTiming(p.note);
    }

    QStringList tail;
    if (extension == QLatin1String("mp4"))
        tail << QStringLiteral("-movflags") << QStringLiteral("+faststart");

    (void) passLogPrefix;
    QStringList single = head;
    /* After every input: -t before one would apply to that input */
    single << subtitles.inputs << QStringLiteral("-t") << seconds(length)
           << video << audio << subtitles.maps << tail << p.part;
    p.passes << single;
    return p;
}

bool ClipExporter::canEncode(const QString &codec) const
{
    return !videoEncoder(codec, m_encoders).isEmpty();
}

qint64 ClipExporter::sourceSize(const QString &path) const
{
    if (m_sourceLookup != path)
    {
        m_sourceLookup = path;
        ++m_sourceLookupId;
        m_sourcePending = false;
    }
    if (path.isEmpty())
        return 0;
    const auto it = m_sourceSizes.find(path);
    if (it != m_sourceSizes.end())
    {
        if (it->size > 0 || !it->retryAfter.hasExpired())
            return it->size;
        m_sourceSizes.erase(it);
    }
    if (m_sourcePending)
        return -1;

    m_sourcePending = true;
    auto self = const_cast<ClipExporter *>(this);
    offThreadLatest(self, MediaTaskScope::SourceSize, [path] {
        const QFileInfo info(path);
        return info.isFile() ? qMax<qint64>(0, info.size()) : qint64(0);
    }, [self, path](qint64 size) {
        self->m_sourcePending = false;
        if (self->m_sourceSizes.size() >= 128)
            self->m_sourceSizes.clear();
        // Cache negative results briefly: sourceChanged triggers a binding
        // that calls sourceSize again, so an immediate miss would spin.
        self->m_sourceSizes.insert(path, SourceSizeEntry{size, QDeadlineTimer(2000)});
        ++self->m_sourceRevision;
        const QPointer<ClipExporter> guard(self);
        const auto request = self->m_sourceLookupId;
        emit self->sourceChanged();
        if (guard && request == self->m_sourceLookupId && self->m_measureWaiting)
            self->measure(self->m_measureParams);
    }, MediaTaskLane::Playback,
    [self, request = m_sourceLookupId] { return request == self->m_sourceLookupId; },
    [self] {
        self->m_sourcePending = false;
        if (self->m_measureWaiting)
        {
            self->m_measureWaiting = false;
            emit self->measuredChanged();
        }
    });
    return -1;
}

static QVariantMap measurementKey(QVariantMap params)
{
    params.remove(QStringLiteral("output"));
    params.remove(QStringLiteral("temporary"));
    params.remove(QStringLiteral("copyToClipboard"));
    return params;
}

static QVariantMap clipOrigin(const QVariantMap &params)
{
    const QString input = params.value(QStringLiteral("input")).toString();
    const QUrl url(input);
    const QString name = url.isLocalFile() ? QFileInfo(url.toLocalFile()).fileName()
                       : url.host().isEmpty() ? QFileInfo(input).fileName()
                       : url.fileName();
    const double start = params.value(QStringLiteral("start")).toDouble();
    const double end = params.value(QStringLiteral("end")).toDouble();
    if (!validClipRange(start, end))
        return {{QStringLiteral("name"), name}};
    return {{QStringLiteral("name"), name},
            {QStringLiteral("start"), start},
            {QStringLiteral("end"), end}};
}

QVariantMap ClipExporter::jobOrigin() const
{
    return clipOrigin(m_params);
}

bool ClipExporter::start(const QVariantMap &params)
{
    if (running() || saveAsPending())
        return false;

    if (findTool(QStringLiteral("ffmpeg")).isEmpty())
    {
        emit finished(false, {}, qtr("FFmpeg was not found. Get it in Tools > Components."),
                      clipOrigin(params));
        if (Components *components = Components::instance())
            QTimer::singleShot(0, components, [components] {
                components->offer(QStringLiteral("ffmpeg"), qtr("Making a clip"));
            });
        return false;
    }

    m_tmp = std::make_unique<QTemporaryDir>();
    QVariantMap planned = params;
    if (!planned.contains(QStringLiteral("bestBytes")) && m_bestBytes > 0.
            && measurementKey(planned) == measurementKey(m_measureParams))
        planned.insert(QStringLiteral("bestBytes"), m_bestBytes);
    const bool wasMeasuring = measuring();
    stopMeasuring();
    m_params = planned;
    m_requireMatroska = false;
    m_retried = false;
    m_cancelled = false;
    m_note.clear();
    m_overLimitBytes = 0;
    m_progressLine.clear();
    planInBackground(planned, [this](Plan p) { started(std::move(p)); });
    emit runningChanged();
    if (wasMeasuring)
        emit measuredChanged();
    return true;
}

void ClipExporter::planInBackground(const QVariantMap &params, std::function<void(Plan)> apply)
{
    m_starting = true;
    const quint64 start = ++m_starts;
    const QString prefix = m_tmp->filePath(QStringLiteral("x264"));
    const auto cancelled = m_planCancelled = std::make_shared<std::atomic_bool>(false);
    const auto complete = [this, start, apply = std::move(apply), cancelled](Plan p) {
        if (start != m_starts || *cancelled)
            return;
        m_planCancelled.reset();
        m_starting = false;
        apply(std::move(p));
    };
    offThread(this, [params, prefix, cancelled, clipboardDirectory = m_plan.clipboardDirectory,
                     requireMatroska = m_requireMatroska, cache = m_probeCache] {
        auto planned = plan(params, prefix, cancelled, requireMatroska, PlanUse::Export, cache);
        // Size retries use the already chosen output and must keep its owner
        // alive through the background planning and any cancellation.
        if (!planned.clipboardDirectory && !params.value(QStringLiteral("output")).toString().isEmpty())
            planned.clipboardDirectory = clipboardDirectory;
        return planned;
    }, complete, MediaTaskLane::Clip, [complete] {
        Plan failure;
        failure.error = mediaTasksBusyText();
        complete(std::move(failure));
    });
}

void ClipExporter::started(Plan plan)
{
    m_plan = std::move(plan);
    if (!m_plan.error.isEmpty())
    {
        finish(false, m_plan.error);
        return;
    }
    const QVariantMap &params = m_params;

    m_length = params.value(QStringLiteral("end")).toDouble()
             - params.value(QStringLiteral("start")).toDouble();
    m_targetBytes = params.value(QStringLiteral("preset")).toString() == QLatin1String("size")
                  ? params.value(QStringLiteral("targetBytes")).toDouble() : 0.;
    m_copyToClipboard = params.value(QStringLiteral("copyToClipboard")).toBool();
    m_pass = 0;
    m_errors.clear();
    m_cancelled = false;
    m_note = m_plan.note;
    if (m_plan.smart)
        runSmartClip();
    else
        runPass();
    if (running())
    {
        if (!m_requireMatroska)
            setProgress(0.);
        emit runningChanged();
    }
}

void ClipExporter::runSmartClip()
{
    m_smart = std::make_shared<SmartClipStatus>();
    m_smart->session = mediaTaskTicket();
    m_overLimitBytes = 0;
    m_elapsed.start();
    m_smartPoll.start();
    const auto complete = [this](QString error) {
        m_smartPoll.stop();
        const bool cancelled = m_smart->cancelled;
        const bool unsupported = m_smart->unsupported;
        const bool pictureSubtitlesOmitted = m_smart->pictureSubtitlesOmitted;
        const bool requiresMatroska = m_smart->requiresMatroska;
        const bool subtitleTimingUnchecked = m_smart->subtitleTimingUnchecked;
        m_smart.reset();
        if (cancelled)
            error = qtr("Cancelled.");
        else if (requiresMatroska)
        {
            if (m_plan.automaticContainer)
            {
                m_requireMatroska = true;
                planInBackground(m_params, [this](Plan p) { started(std::move(p)); });
                return;
            }
            error = overlappingSubtitlesError();
        }
        else if (unsupported)
        {
            startFallback();
            return;
        }
        if (error.isEmpty())
            error = QFileInfo(m_plan.part).size() > 0
                ? publish() : qtr("The clip came out empty. Choose another part and try again.");
        if (error.isEmpty())
        {
            if (subtitleTimingUnchecked)
                noteUncheckedSubtitleTiming(m_note);
            if (pictureSubtitlesOmitted)
                appendClipNote(m_note, pictureSubtitlesOmittedNote());
        }
        finish(error.isEmpty(), error);
    };
    offThread(this, [clip = *m_plan.smart, clipboardDirectory = m_plan.clipboardDirectory,
                     staging = m_plan.staging, status = m_smart]() mutable {
        const auto error = exportSmartClip(clip, *status);
        staging.reset();
        clipboardDirectory.reset();
        return error;
    }, complete, MediaTaskLane::Clip, [complete] {
        complete(mediaTasksBusyText());
    });
}

/* The exact cut cannot handle this video (another codec, or an H.264 stream
 * it cannot splice): cut it at keyframes as Original did before, or
 * re-encode it when the user asked for that. The note says which. */
void ClipExporter::startFallback()
{
    const bool reencode = m_params.value(QStringLiteral("reencodeInexact")).toBool();
    QVariantMap params = m_params;
    params.insert(QStringLiteral("preset"), reencode ? QStringLiteral("quality") : QStringLiteral("keyframe"));
    const QString reencoded = qtr("This video cannot be cut exactly: the clip was re-encoded.");
    const QString atKeyframe = qtr("This video cannot be cut exactly: the clip starts at the keyframe before the chosen start.");
    // A chosen MP4 can be incompatible with the original video. Report
    // that error instead of silently overriding an explicit copy choice.
    planInBackground(params, [this, params, reencode, reencoded, atKeyframe](Plan p) {
        if (p.error.isEmpty())
            p.note = (reencode ? reencoded : atKeyframe)
                   + (p.note.isEmpty() ? QString() : QLatin1Char(' ') + p.note);
        m_params = params;
        started(std::move(p));
    });
}

double ClipExporter::estimateBytes(const QVariantMap &params) const
{
    QString input = params.value(QStringLiteral("input")).toString();
    if (const QUrl url(input); url.isLocalFile())
        input = url.toLocalFile();
    const double length = params.value(QStringLiteral("end")).toDouble()
                        - params.value(QStringLiteral("start")).toDouble();
    const double mediaLength = params.value(QStringLiteral("mediaLength")).toDouble();
    const qint64 sourceBytes = sourceSize(input);
    if (length <= 0. || mediaLength <= 0. || sourceBytes <= 0)
        return 0.;

    const QString preset = params.value(QStringLiteral("preset"), QStringLiteral("copy")).toString();

    /* The source's average rate; copying keeps it */
    const double sourceRate = double(sourceBytes) / mediaLength;
    if ((preset == QLatin1String("copy") || preset == QLatin1String("keyframe"))
            && !params.value(QStringLiteral("vertical")).toBool())
        return sourceRate * length;

    /* A rough guess only, until a few pieces are encoded: re-encoding
     * at the quality setting lands near the rate of the source (a phone or
     * a game recorder already spends what the picture needs), H.265 and
     * AV1 needing about 60% and 50% of what H.264 does */
    const QString codec = params.value(QStringLiteral("codec"), QStringLiteral("h264")).toString();
    const double codecFactor = codec == QLatin1String("av1") ? 0.5
                             : codec == QLatin1String("hevc") ? 0.6 : 1.;
    const double guess = sourceRate * codecFactor * length;
    if (preset == QLatin1String("size"))
        return std::min(guess, params.value(QStringLiteral("targetBytes")).toDouble() * 0.95);
    return guess;
}

void ClipExporter::stopMeasuring()
{
    ++m_measureRequest;
    m_samplePlanning = false;
    m_measureWaiting = false;
    auto scratch = std::move(m_meterTmp);
    if (!m_meter)
        return;
    /* not waited for: it goes away by itself once it has ended */
    QProcess *meter = m_meter;
    m_meter = nullptr;
    meter->disconnect(this);
    if (meter->state() == QProcess::NotRunning)
    {
        meter->deleteLater();
        return;
    }
    // The view can go away before QProcess delivers its final signal.
    // Keep reaping it in the GUI thread without blocking the view.
    retireGuiMediaProcess(meter);
    connect(meter, &QProcess::finished, meter, [meter, scratch] { meter->deleteLater(); });
    connect(meter, &QProcess::errorOccurred, meter, [meter](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            meter->deleteLater();
    });
    killMediaHelper(meter);
}

/* Work that runs alongside playback gets the processor only when playback
 * does not need it: below normal on Windows, niceness 10 elsewhere (it was
 * left at the player's own priority there, and a dense thumbnail pass
 * decoding a whole 1080p file then took the cores from the playing video) */
static void inBackground(QProcess *process, bool noWindow)
{
#ifdef _WIN32
    process->setCreateProcessArgumentsModifier([noWindow](QProcess::CreateProcessArguments *a) {
        a->flags |= BELOW_NORMAL_PRIORITY_CLASS;
        if (noWindow)
            a->flags |= CREATE_NO_WINDOW;
    });
#else
    (void) noWindow;
    /* Runs in the child between fork and exec: a system call only */
    process->setChildProcessModifier([] { (void) setpriority(PRIO_PROCESS, 0, 10); });
#endif
}

static void lowPriority(QProcess *process)
{
    /* Measuring should never slow playback down */
    inBackground(process, true);
}

void ClipExporter::measure(const QVariantMap &params)
{
    if (running())
        return;
    stopMeasuring();
    m_measuredBytes = 0.;
    m_bestBytes = 0.;
    m_measureParams = params;

    QString input = params.value(QStringLiteral("input")).toString();
    if (const QUrl url(input); url.isLocalFile())
        input = url.toLocalFile();
    const double start = params.value(QStringLiteral("start")).toDouble();
    const double end = params.value(QStringLiteral("end")).toDouble();
    const double length = end - start;
    const QString preset = params.value(QStringLiteral("preset"), QStringLiteral("copy")).toString();
    const qint64 sourceBytes = validClipRange(start, end) ? sourceSize(input) : 0;
    m_measureWaiting = sourceBytes < 0; /* measured again once known */
    if (sourceBytes <= 0)
    {
        emit measuredChanged();
        return;
    }

    const bool vertical = params.value(QStringLiteral("vertical")).toBool();
    if ((preset == QLatin1String("copy") || preset == QLatin1String("keyframe")) && !vertical)
    {
        const auto tracks = params.value(QStringLiteral("tracks")).toList();
        m_measuredAudio.clear();
        m_measureAllAudio = tracks.isEmpty();
        bool changed = !tracks.isEmpty()
            && params.value(QStringLiteral("boost"), 1.).toDouble() > 1.001;
        for (const QVariant &value : tracks)
        {
            const QVariantMap track = value.toMap();
            if (!track.value(QStringLiteral("enabled"), true).toBool())
                continue;
            changed |= std::abs(track.value(QStringLiteral("volume"), 1.).toDouble() - 1.) > 0.001;
            m_measuredAudio << track.value(QStringLiteral("index")).toInt();
        }
        m_measureMix = params.value(QStringLiteral("merge")).toBool() && m_measuredAudio.size() > 1;
        const QString extension = QFileInfo(params.value(QStringLiteral("output")).toString()).suffix();
        const bool mp4 = extension.compare(QLatin1String("mp4"), Qt::CaseInsensitive) == 0
            || (extension.isEmpty() && !m_measureAllAudio && (m_measureMix || m_measuredAudio.size() <= 1));
        // Exact MP4 always encodes AAC. For lossless MKV, use the source
        // audio packet sizes as an approximation instead of AAC rates.
        m_measureAac = preset == QLatin1String("copy") ? mp4 : changed || m_measureMix;
        if (!m_measureAac && m_measureMix)
            m_measuredAudio.resize(1);

        /* Packet sizes are an estimate. ffprobe seeks back to a keyframe;
         * Original may also encode some of those packets at a different rate. */
        auto *meter = m_meter = watched(new GuiMediaProcess(this));
        auto packets = std::make_shared<ClipPackets>(end);
        meter->setProgram(findTool(QStringLiteral("ffprobe")));
        meter->setArguments({
            QStringLiteral("-v"), QStringLiteral("error"),
            QStringLiteral("-read_intervals"),
            QStringLiteral("%1%%2").arg(seconds(start), seconds(end)),
            QStringLiteral("-show_entries"),
            QStringLiteral("packet=codec_type,stream_index,pts_time,size:stream=index,codec_type,channels:stream_disposition=attached_pic"),
            QStringLiteral("-of"), QStringLiteral("compact=p=1:nk=0"),
            input,
        });
        meter->setStandardErrorFile(QProcess::nullDevice());
        lowPriority(meter);
        connect(meter, &QProcess::readyReadStandardOutput, this, [meter, packets] {
            packets->add(meter->readAllStandardOutput());
        });
        connect(meter, &QProcess::finished, this, [this, meter, packets, length](int code, QProcess::ExitStatus status) {
            packets->add(meter->readAllStandardOutput());
            m_meter = nullptr;
            meter->deleteLater();
            const int copied = m_measureAac ? 0 : m_measureAllAudio ? -1 : m_measuredAudio.size();
            const QList<int> copiedTracks = m_measureAac ? QList<int>{} : m_measuredAudio;
            double bytes = status == QProcess::NormalExit && code == 0
                ? packets->bytes(copiedTracks, copied) : -1.;
            if (bytes >= 0. && m_measureAac)
            {
                const auto rates = audioRates(packets->audioChannels(), m_measuredAudio,
                                              m_measureAllAudio, m_measureMix, false);
                bytes += std::accumulate(rates.cbegin(), rates.cend(), 0) * 125. * length;
            }
            m_measuredBytes = bytes < 0. ? estimateBytes(m_measureParams) : bytes * 1.01;
            emit measuredChanged();
        });
        QTimer::singleShot(30000, meter, [meter] {
            if (meter->state() != QProcess::NotRunning)
                killMediaHelper(meter); // a long/sleeping probe falls back to the rough size
        });
        startMediaHelper(*meter);
        emit measuredChanged();
        return;
    }

    /* Re-encoding: the whole clip when short, else three pieces spread
     * over it, so both calm and busy parts count */
    m_samples.clear();
    m_sampledSeconds = 0.;
    m_sampledBytes = 0.;
    if (length <= 8.)
        m_samples << qMakePair(start, length);
    else
        for (double at : { 1. / 6., 3. / 6., 5. / 6. })
            m_samples << qMakePair(start + length * at - 1., 2.);
    m_meterTmp = std::make_shared<QTemporaryDir>();
    measureNextSample();
}

void ClipExporter::measureNextSample()
{
    if (m_samples.isEmpty())
    {
        const double length = m_measureParams.value(QStringLiteral("end")).toDouble()
                            - m_measureParams.value(QStringLiteral("start")).toDouble();
        m_measuredBytes = m_sampledSeconds > 0. ? m_sampledBytes / m_sampledSeconds * length : 0.;
        /* The pieces are encoded at full quality: what the clip would weigh
         * without a limit */
        m_bestBytes = m_measuredBytes;
        /* The pieces are too short for the limit to bite: it caps the
         * size of the whole, and only lowers it */
        if (m_measureParams.value(QStringLiteral("preset")).toString() == QLatin1String("size"))
            m_measuredBytes = std::min(m_measuredBytes,
                                       m_measureParams.value(QStringLiteral("targetBytes")).toDouble() * 0.95);
        m_meterTmp.reset();
        emit measuredChanged();
        return;
    }

    const auto [start, length] = m_samples.takeFirst();
    QVariantMap params = m_measureParams;
    params[QStringLiteral("start")] = start;
    params[QStringLiteral("end")] = start + length;
    const auto use = params.value(QStringLiteral("preset")).toString() == QLatin1String("size")
        ? PlanUse::SizeSample : PlanUse::QualitySample;
    if (use == PlanUse::SizeSample)
        params[QStringLiteral("preset")] = QStringLiteral("quality");
    params[QStringLiteral("output")] = QString();
    params[QStringLiteral("temporary")] = false;
    const quint64 request = m_measureRequest;
    m_samplePlanning = true;
    emit measuredChanged();
    offThreadLatest(this, MediaTaskScope::ClipSample, [params, use, cache = m_probeCache] {
        return plan(params, QString(), {}, false, use, cache);
    },
              [this, length](const Plan &p) {
        m_samplePlanning = false;
        if (!p.error.isEmpty() || p.passes.size() != 1 || !m_meterTmp || !m_meterTmp->isValid())
        {
            m_samples.clear();
            m_sampledSeconds = 0.;
            measureNextSample();
            return;
        }

        QStringList args = p.passes.first();
        const auto scratch = m_meterTmp;
        const QString output = scratch->filePath(QStringLiteral("sample.") + QFileInfo(p.output).suffix());
        args.last() = output;
        auto *meter = m_meter = watched(new GuiMediaProcess(this));
        meter->setProgram(findTool(QStringLiteral("ffmpeg")));
        meter->setArguments(args);
        meter->setStandardOutputFile(QProcess::nullDevice());
        meter->setStandardErrorFile(QProcess::nullDevice());
        lowPriority(meter);
        connect(meter, &QProcess::finished, this,
                [this, meter, scratch, output, length](int code, QProcess::ExitStatus status) {
            meter->deleteLater();
            m_meter = nullptr;
            const qint64 bytes = QFileInfo(output).size();
            if (status == QProcess::NormalExit && code == 0 && bytes > 0)
            {
                m_sampledBytes += bytes;
                m_sampledSeconds += length;
            }
            else
            {
                m_samples.clear();
                m_sampledSeconds = 0.; // don't extrapolate from a biased subset
            }
            QFile::remove(output);
            measureNextSample();
        });
        QTimer::singleShot(30000, meter, [meter] {
            if (meter->state() != QProcess::NotRunning)
                killMediaHelper(meter);
        });
        startMediaHelper(*meter);
    }, MediaTaskLane::Background, [this, request] { return request == m_measureRequest; },
    [this] {
        m_samplePlanning = false;
        m_samples.clear();
        m_sampledSeconds = 0.;
        measureNextSample();
    });
}

bool ClipExporter::requestSaveAs(const QVariantMap &params)
{
    if (running() || saveAsPending())
        return false;
    const auto cancelled = m_saveAsCancelled = std::make_shared<std::atomic_bool>(false);
    const QPointer<QWindow> owner = QGuiApplication::focusWindow();
    const bool hadOwner = !owner.isNull();
    const auto complete = [this, params, cancelled, owner, hadOwner](const Plan &suggestion) {
        if (m_saveAsCancelled != cancelled || *cancelled)
            return;

        if (hadOwner && !owner)
        {
            cancelSaveAs();
            return;
        }
        if (!suggestion.error.isEmpty() || suggestion.output.isEmpty())
        {
            const QPointer<ClipExporter> self(this);
            m_saveAsCancelled.reset();
            emit saveAsPendingChanged();
            if (self && !saveAsPending() && !running())
                emit saveAsFailed(suggestion.error, clipOrigin(params));
            return;
        }

        auto *dialog = new QFileDialog(nullptr, qtr("Save clip as"));
        m_saveAsDialog = dialog;
        const QString mp4 = QStringLiteral("MP4 (*.mp4)");
        const QString mkv = QStringLiteral("MKV (*.mkv)");
        const QString suffix = QFileInfo(suggestion.output).suffix();
        dialog->setAcceptMode(QFileDialog::AcceptSave);
        dialog->setOption(QFileDialog::DontConfirmOverwrite);
        dialog->setNameFilters({mp4, mkv});
        dialog->selectNameFilter(suffix == QLatin1String("mkv") ? mkv : mp4);
        dialog->setDefaultSuffix(suffix);
        dialog->selectFile(suggestion.output);
        if (owner)
        {
            // The main view is a QQuickWindow, not a QWidget parent.
            dialog->winId();
            if (auto *window = dialog->windowHandle())
                window->setTransientParent(owner);
        }
        connect(dialog, &QFileDialog::filterSelected, dialog, [dialog, mkv](const QString &filter) {
            dialog->setDefaultSuffix(filter == mkv ? QStringLiteral("mkv") : QStringLiteral("mp4"));
        });
        connect(dialog, &QFileDialog::finished, this, [this, dialog, params, cancelled](int result) {
            if (m_saveAsCancelled != cancelled || *cancelled)
                return;
            const QString selected = result == QDialog::Accepted ? dialog->selectedFiles().value(0) : QString();
            m_saveAsDialog = nullptr;
            m_saveAsCancelled.reset();
            dialog->deleteLater();
            const QPointer<ClipExporter> self(this);
            emit saveAsPendingChanged();
            if (self && !saveAsPending() && !running() && !selected.isEmpty())
            {
                QVariantMap snapshot = params;
                snapshot.insert(QStringLiteral("output"), selected);
                emit saveAsAccepted(snapshot);
            }
        });
        dialog->open();
    };
    offThread(this, [params, cancelled, cache = m_probeCache] {
        return plan(params, QString(), cancelled, false, PlanUse::Suggestion, cache);
    }, complete, MediaTaskLane::User, [complete] {
        Plan failure;
        failure.error = mediaTasksBusyText();
        complete(failure);
    });
    emit saveAsPendingChanged();
    return true;
}

void ClipExporter::resetSaveAs()
{
    if (m_saveAsCancelled)
        *std::exchange(m_saveAsCancelled, {}) = true;
    if (auto *dialog = m_saveAsDialog.data())
    {
        m_saveAsDialog = nullptr;
        dialog->disconnect(this);
        dialog->reject();
        dialog->deleteLater();
    }
}

void ClipExporter::cancelSaveAs()
{
    if (!saveAsPending())
        return;
    resetSaveAs();
    emit saveAsPendingChanged();
}

void ClipExporter::reveal(const QString &path) const
{
    if (path.isEmpty())
        return;
#ifdef _WIN32
    startWindowsExplorer(path, ExplorerMode::Reveal);
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
#endif
}

void ClipExporter::cancel()
{
    if (m_smart)
    {
        m_smart->cancelled = true;
        return;
    }
    if (m_starting)
    {
        ++m_starts; /* its plan will be dropped */
        if (m_planCancelled)
            *m_planCancelled = true;
        m_starting = false;
        finish(false, qtr("Cancelled."));
        return;
    }
    if (!m_process)
        return;
    m_errors = "Cancelled.";
    m_cancelled = true;
    killMediaHelper(m_process);
}

void ClipExporter::runPass()
{
    m_process = new GuiMediaProcess(this);
    m_process->setProgram(findTool(QStringLiteral("ffmpeg")));
    m_process->setArguments(m_plan.passes.at(m_pass));
    connect(m_process, &QProcess::readyReadStandardOutput, this, &ClipExporter::onOutput);
    connect(m_process, &QProcess::readyReadStandardError, this, [this] {
        appendFfmpegErrors(m_errors, m_process->readAllStandardError());
    });
    connect(m_process, &QProcess::finished, this, &ClipExporter::onFinished);
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        /* Not started: no finished() will come */
        if (error != QProcess::FailedToStart || !m_process)
            return;
        m_process->deleteLater();
        m_process = nullptr;
        finish(false, qtr("Could not start FFmpeg. Check it in Tools > Components."));
    });
    m_elapsed.start();
    startMediaHelper(*m_process);
}

void ClipExporter::onOutput()
{
    /* -progress writes key=value lines; out_time_us is the position
     * reached. A read can end in the middle of a line: keep that part. */
    static const QRegularExpression outTime(QStringLiteral("out_time_(?:us|ms)=(\\d+)\\n"));
    m_progressLine += m_process->readAllStandardOutput();
    const int end = m_progressLine.lastIndexOf('\n');
    if (end < 0)
        return;
    const QString text = QString::fromUtf8(m_progressLine.left(end + 1));
    m_progressLine.remove(0, end + 1);
    double reached = -1.;
    for (auto it = outTime.globalMatch(text); it.hasNext(); )
        reached = it.next().captured(1).toDouble() / 1e6;
    if (reached < 0. || m_length <= 0.)
        return;

    const double passes = m_plan.passes.size();
    updateProgress((m_pass + std::clamp(reached / m_length, 0., 1.)) / passes);
}

void ClipExporter::updateProgress(double progress)
{
    if (m_requireMatroska)
        progress = std::max(progress, m_progress);
    setProgress(progress);
    /* Time left at the pace so far, once there is a pace to go by */
    const double elapsed = m_elapsed.elapsed() / 1000.;
    const double left = m_progress > 0.02 && elapsed > 1.
                      ? elapsed * (1. - m_progress) / m_progress : -1.;
    if (left != m_secondsLeft)
    {
        m_secondsLeft = left;
        emit secondsLeftChanged();
    }
}

void ClipExporter::onFinished(int exitCode, QProcess::ExitStatus status)
{
    m_process->deleteLater();
    m_process = nullptr;

    /* ffmpeg may have ended on its own just before the cancel: no kill
     * then, but the clip is not published either */
    if (m_cancelled)
    {
        finish(false, qtr("Cancelled."));
        return;
    }
    if (status != QProcess::NormalExit || exitCode != 0)
    {
        qWarning("Clip export: ffmpeg ended with code %d: %s", exitCode,
                 qUtf8Printable(ffmpegErrorSummary(m_errors, m_plan.input, QFileInfo(m_plan.part).path())));
        finish(false, m_errors.contains("No space left on device")
            ? qtr("Could not write the clip. Check the free disk space and the access to the folder.")
            : qtr("Could not make the clip. Check the video or choose other settings, and try again."));
        return;
    }

    if (++m_pass < m_plan.passes.size())
    {
        runPass();
        return;
    }
    /* The limit is aimed under, not promised by every encoder (libaom
     * goes over by some 15%): once, the clip is made again at a rate lowered
     * by as much as it went over. The file is the one this export has just
     * made (-n refuses an existing one), nothing else is removed. */
    const qint64 size = QFileInfo(m_plan.part).size();
    if (size <= 0)
    {
        finish(false, qtr("The clip came out empty. Choose another part and try again."));
        return;
    }
    if (m_targetBytes > 0. && size > m_targetBytes && !m_retried)
    {
        m_retried = true;
        QVariantMap again = m_params;
        again.insert(QStringLiteral("bestBytes"), 1e18);
        again.insert(QStringLiteral("rateScale"), m_targetBytes / double(size) * 0.93);
        // Replan off the interface thread, with the same destination and
        // cancellation boundary. Keep the first good staged file until the
        // new plan is ready; a cancelled retry never publishes either file.
        again.insert(QStringLiteral("output"), m_plan.output);
        planInBackground(again, [this, size](Plan retry) {
            if (!retry.error.isEmpty())
            {
                completeExport(size);
                return;
            }
            m_plan = std::move(retry);
            m_pass = 0;
            m_errors.clear();
            m_progressLine.clear();
            runPass();
            if (running())
                setProgress(0.);
        });
        return;
    }
    completeExport(size);
}

void ClipExporter::completeExport(qint64 size)
{
    if (m_targetBytes > 0. && size > m_targetBytes)
        m_overLimitBytes = size;
    else
        m_overLimitBytes = 0;
    const QString error = publish();
    finish(error.isEmpty(), error);
}

/* The name can have been claimed at any time since planning. Keep the
 * existing file and publish under the first free sibling name instead. */
QString ClipExporter::publish()
{
    const auto nativePath = [](const QString &path) -> std::filesystem::path {
#ifdef _WIN32
        return QDir::toNativeSeparators(path).toStdWString();
#else
        return QFile::encodeName(path).constData();
#endif
    };

    const auto part = nativePath(m_plan.part);
    const QFileInfo requested(m_plan.output);
    for (int i = 1; i <= 100; ++i)
    {
        const QString output = i == 1 ? m_plan.output : requested.dir().filePath(
            requested.completeBaseName() + QStringLiteral("_%1").arg(i)
            + (requested.suffix().isEmpty() ? QString() : QLatin1Char('.') + requested.suffix()));
        const auto result = publishNewClip(part, nativePath(output));
        if (result == ClipPublish::Published)
        {
            m_plan.output = output;
            return {};
        }
        if (result != ClipPublish::Occupied)
            break;
    }
    if (m_plan.staging)
    {
        preserveFinishedClip(*m_plan.staging);
        if (m_plan.clipboardDirectory)
            m_plan.clipboardDirectory->setAutoRemove(false);
        return qtr("The clip could not be saved as %1. The finished clip was kept at %2.")
            .arg(QDir::toNativeSeparators(m_plan.output),
                 QDir::toNativeSeparators(QFileInfo(m_plan.part).absoluteFilePath()));
    }
    return qtr("The clip could not be saved as %1. Choose another folder.").arg(QDir::toNativeSeparators(m_plan.output));
}

void ClipExporter::finish(bool ok, QString error)
{
    const QString output = ok ? m_plan.output : QString();
    const QVariantMap origin = jobOrigin();
    const bool copy = ok && m_copyToClipboard;
    if (copy && m_plan.clipboardDirectory)
        stampClipboardClip(*m_plan.clipboardDirectory, output);
    const bool progressDone = ok && !qFuzzyCompare(m_progress, 1.);
    if (ok)
        m_progress = 1.;

    m_plan = {};
    m_planCancelled.reset();
    m_tmp.reset();
    m_progressLine.clear();
    m_secondsLeft = -1.;

    // Slots may start another export. No old job state is read after
    // publishing the completion or clipboard notification.
    if (copy)
    {
        auto mime = new QMimeData;
        mime->setUrls({QUrl::fromLocalFile(output)});
        QGuiApplication::clipboard()->setMimeData(mime);
        pruneOldClipboardClips();
    }
    emit secondsLeftChanged();
    if (progressDone)
        emit progressChanged();
    emit runningChanged();
    emit finished(ok, output, error, origin);
}

void ClipExporter::setProgress(double progress)
{
    if (qFuzzyCompare(m_progress, progress))
        return;
    m_progress = progress;
    emit progressChanged();
}

// WaveformLoader

static constexpr int waveformSampleRate = 4000;

WaveformLoader::WaveformLoader(QObject *parent)
    : QObject(parent)
{
}

WaveformLoader::~WaveformLoader()
{
    stop();
}

void WaveformLoader::stop()
{
    auto *process = m_process;
    m_process = nullptr;
    if (!process)
        return;
    process->disconnect(this);
    if (process->state() == QProcess::NotRunning)
    {
        process->deleteLater();
        return;
    }
    // The view can go away before QProcess delivers its final signal.
    // Keep reaping it in the GUI thread without blocking the view.
    retireGuiMediaProcess(process);
    connect(process, &QProcess::errorOccurred, process, [process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            process->deleteLater();
    });
    connect(process, &QProcess::finished, process, &QObject::deleteLater);
    connect(process, &QProcess::readyReadStandardOutput, process, [process] {
        process->readAllStandardOutput();
    });
    killMediaHelper(process);
}

void WaveformLoader::clear()
{
    ++m_loads;
    stop();
    m_path.clear();
    m_cacheDir.clear();
    m_cacheLifetime.reset();
    m_tracks.clear();
    m_loaded.clear();
    m_attempted.clear();
    m_current = -1;
    if (m_loading)
    {
        m_loading = false;
        emit loadingChanged();
    }
    emit tracksChanged();
}

/* A big file on a network drive (or not a file at all): reading it through
 * for every key frame takes the bandwidth the playback needs; on a slow share the video stalled, the sound dropped and a new file
 * took half a minute to open. Asked off the GUI thread. */
static bool slowToReadThrough(const QString &path)
{
    QString local = path;
    if (local.contains(QLatin1String("://")))
    {
        const QUrl url(local);
        if (!url.isLocalFile())
            return true;
        local = url.toLocalFile();
    }
    bool network = false;
#ifdef _WIN32
    QString native = QDir::toNativeSeparators(local);
    if (native.startsWith(QLatin1String("\\\\?\\")) && native.size() > 6
        && native[5] == QLatin1Char(':'))
        native.remove(0, 4); // extended local or mapped drive letter
    if (native.startsWith(QLatin1String("\\\\")))
        network = true;
    else if (native.size() > 2 && native[1] == QLatin1Char(':'))
    {
        const UINT type = GetDriveTypeW(QString(native.left(2) + QLatin1Char('\\')).toStdWString().c_str());
        network = type == DRIVE_REMOTE || type == DRIVE_UNKNOWN || type == DRIVE_NO_ROOT_DIR;
    }
#elif defined(__linux__)
    struct statfs fs;
    if (statfs(QFile::encodeName(local).constData(), &fs) == 0)
    {
        switch ((unsigned long)fs.f_type)
        {
            case 0x6969:       /* NFS */
            case 0xFF534D42:   /* CIFS */
            case 0xFE534D42:   /* SMB2 */
            case 0x517B:       /* SMB */
            case 0x65735546:   /* FUSE (sshfs, gvfs) */
                network = true;
                break;
        }
    }
    else
        return true;
#endif
    /* Small ones (songs) are read in a moment even there */
    if (!network)
        return false;
    const QFileInfo info(local);
    // An unavailable network file is not evidence of a small file.
    return !info.isFile() || info.size() > 48ll * 1024 * 1024;
}

void WaveformLoader::load(const QString &path, bool allowSlow)
{
    clear();
    if (path.isEmpty())
        return;
    m_path = path;
    const quint64 load = ++m_loads;
    m_loading = true;
    emit loadingChanged();
    struct Source {
        PreviewCacheLocation cache;
        bool cacheOnly = false;
        QVector<QVector<float>> cached;
    };
    // Even an audio-only decode can read the entire network recording.
    // Use cached tracks without probing slow media unless enabled explicitly.
    offThreadLatest(this, MediaTaskScope::Waveform, [path, allowSlow] {
        Source source;
        source.cache = cacheDirFor(path, QStringLiteral("waveforms-v2"));
        source.cacheOnly = !allowSlow && slowToReadThrough(path);
        if (source.cacheOnly && !source.cache.directory.isEmpty())
        {
            for (int track = 0; track < 64; ++track)
            {
                auto peaks = readWaveformPeaks(waveformCacheFile(source.cache.directory, track));
                if (!peaks.isEmpty())
                {
                    source.cached.resize(track + 1);
                    source.cached[track] = std::move(peaks);
                }
            }
        }
        return source;
    }, [this, load](const Source &source) {
        m_cacheDir = source.cache.directory;
        m_cacheLifetime = source.cache.lifetime;
        if (source.cacheOnly)
        {
            m_tracks = source.cached;
            m_loaded = QVector<bool>(m_tracks.size(), false);
            for (qsizetype track = 0; track < m_tracks.size(); ++track)
                m_loaded[track] = !m_tracks[track].isEmpty();
            m_attempted = m_loaded;
            emit tracksChanged();
            if (load != m_loads)
                return;
            for (qsizetype track = 0; track < m_loaded.size(); ++track)
                if (m_loaded[track])
                {
                    emit trackLoaded(track);
                    if (load != m_loads)
                        return;
                }
        }
        else if (!findTool(QStringLiteral("ffprobe")).isEmpty()
                 && !findTool(QStringLiteral("ffmpeg")).isEmpty())
        {
            probe();
            return;
        }
        m_loading = false;
        emit loadingChanged();
    }, MediaTaskLane::Playback, [this, load] { return load == m_loads; },
    [this] {
        m_loading = false;
        emit loadingChanged();
    });
}

void WaveformLoader::probe()
{
    m_process = watched(new GuiMediaProcess(this));
    m_process->setProgram(findTool(QStringLiteral("ffprobe")));
    m_process->setArguments({ QStringLiteral("-v"), QStringLiteral("error"),
                              QStringLiteral("-select_streams"), QStringLiteral("a"),
                              QStringLiteral("-show_entries"), QStringLiteral("stream=index"),
                              QStringLiteral("-of"), QStringLiteral("csv=p=0"), m_path });
    const quint64 load = m_loads;
    m_process->setStandardErrorFile(QProcess::nullDevice());
    connect(m_process, &QProcess::finished, this, [this, load](int exitCode, QProcess::ExitStatus status) {
        const QByteArray out = m_process->readAllStandardOutput();
        m_process->deleteLater();
        m_process = nullptr;

        int count = 0;
        if (status == QProcess::NormalExit && exitCode == 0)
            for (const QByteArray &line : out.split('\n'))
                if (!line.trimmed().isEmpty() && ++count == 64)
                    break;
        const QString dir = m_cacheDir;
        const auto loaded = [this, load, count](const QVector<QVector<float>> &tracks) {
            if (load != m_loads)
                return;
            m_tracks = tracks;
            m_tracks.resize(count); // An unavailable cache is equivalent to no cached tracks.
            m_loaded = QVector<bool>(count, false);
            for (int track = 0; track < count; ++track)
                m_loaded[track] = !m_tracks[track].isEmpty();
            m_attempted = m_loaded;
            emit tracksChanged();
            if (load != m_loads)
                return;
            for (int track = 0; track < count; ++track)
                if (m_loaded[track])
                {
                    emit trackLoaded(track);
                    if (load != m_loads)
                        return;
                }
            decodeNext();
        };
        offThread(this, [dir, count, lifetime = m_cacheLifetime] {
            QVector<QVector<float>> tracks(count);
            if (lifetime && !dir.isEmpty())
                for (int track = 0; track < count; ++track)
                    tracks[track] = readWaveformPeaks(waveformCacheFile(dir, track));
            return tracks;
        }, loaded, MediaTaskLane::Playback, [loaded] { loaded({}); });
    });
    auto *probeProcess = m_process;
    QTimer::singleShot(15000, probeProcess, [probeProcess] {
        if (probeProcess->state() != QProcess::NotRunning)
            killMediaHelper(probeProcess);
    });
    startMediaHelper(*m_process);
}

void WaveformLoader::decodeNext()
{
    m_current = -1;
    for (int track = 0; track < m_attempted.size(); ++track)
        if (!m_attempted[track])
        {
            m_current = track;
            break;
        }
    if (m_current < 0)
    {
        m_loading = false;
        emit loadingChanged();
        return;
    }

    m_pending.clear();
    m_peak = 0.f;
    m_samplesInPeak = 0;
    m_samplesPerPeak = waveformSampleRate / peaksPerSecond;
    m_tracks[m_current].clear();

    /* Mono, low rate 16-bit PCM is plenty for peaks and fast to decode */
    m_process = watched(new GuiMediaProcess(this));
    m_process->setProgram(findTool(QStringLiteral("ffmpeg")));
    m_process->setArguments({ QStringLiteral("-hide_banner"), QStringLiteral("-nostdin"),
                              QStringLiteral("-loglevel"), QStringLiteral("error"),
                              QStringLiteral("-i"), m_path,
                              QStringLiteral("-map"), QStringLiteral("0:a:%1").arg(m_current),
                              QStringLiteral("-ac"), QStringLiteral("1"),
                              QStringLiteral("-ar"), QString::number(waveformSampleRate),
                              QStringLiteral("-f"), QStringLiteral("s16le"), QStringLiteral("pipe:1") });
    auto *process = m_process;
    process->setStandardErrorFile(QProcess::nullDevice());
    auto *idle = new QTimer(process);
    idle->setSingleShot(true);
    idle->setInterval(30000);
    connect(process, &QProcess::readyReadStandardOutput, this, [this, idle] {
        idle->start();
        onDecodeOutput();
    });
    connect(idle, &QTimer::timeout, process, [process] { killMediaHelper(process); });
    connect(process, &QProcess::finished, this, &WaveformLoader::onDecodeFinished);
    idle->start();
    startMediaHelper(*process);
}

void WaveformLoader::onDecodeOutput()
{
    m_pending += m_process->readAllStandardOutput();
    const int samples = m_pending.size() / 2;
    const auto *data = reinterpret_cast<const unsigned char *>(m_pending.constData());
    QVector<float> &peaks = m_tracks[m_current];
    for (int i = 0; i < samples; ++i)
    {
        const int16_t sample = int16_t(data[2 * i] | (data[2 * i + 1] << 8));
        m_peak = std::max(m_peak, std::abs(sample) / 32768.f);
        if (++m_samplesInPeak == m_samplesPerPeak)
        {
            appendWaveformPeak(peaks, m_peak, m_samplesPerPeak);
            m_peak = 0.f;
            m_samplesInPeak = 0;
        }
    }
    m_pending.remove(0, samples * 2);
}

void WaveformLoader::onDecodeFinished(int exitCode, QProcess::ExitStatus status)
{
    onDecodeOutput();
    m_process->deleteLater();
    m_process = nullptr;

    const quint64 load = m_loads;
    const int track = m_current;
    m_attempted[track] = true;
    if (status != QProcess::NormalExit || exitCode != 0 || !m_pending.isEmpty())
    {
        m_tracks[track].clear(); // a truncated decode is not a waveform for the whole media
    }
    else
    {
        if (m_samplesInPeak > 0)
            appendWaveformPeak(m_tracks[track], m_peak, m_samplesPerPeak);
        m_loaded[track] = !m_tracks[track].isEmpty();
        if (m_loaded[track])
        {
            const QVector<float> peaks = m_tracks[track];
            if (m_cacheLifetime && !m_cacheDir.isEmpty())
            {
                const QString file = waveformCacheFile(m_cacheDir, track);
                offThread(this, [file, peaks, lifetime = m_cacheLifetime] {
                    if (!lifetime || !writeWaveformPeaks(file, peaks))
                        return false;
                    PreviewCacheGeneration::touch(QFileInfo(file).absolutePath());
                    return true;
                }, [](bool) {});
            }
            emit trackLoaded(track);
        }
    }
    if (load == m_loads)
        decodeNext();
}

bool WaveformLoader::isLoaded(int track) const
{
    return track >= 0 && track < m_loaded.size() && m_loaded[track];
}

QVariantList WaveformLoader::peaks(int track, int count) const
{
    QVariantList result;
    if (!isLoaded(track) || count <= 0)
        return result;

    const QVector<float> &source = m_tracks[track];
    if (source.isEmpty())
        return result;

    result.reserve(count);
    for (int i = 0; i < count; ++i)
    {
        /* Each output bin keeps the loudest peak it covers */
        const qsizetype from = qsizetype(double(i) * source.size() / count);
        const qsizetype to = std::max(from + 1, qsizetype(double(i + 1) * source.size() / count));
        float peak = 0.f;
        for (qsizetype j = from; j < to && j < source.size(); ++j)
            peak = std::max(peak, source[j]);
        result.append(double(peak));
    }
    return result;
}

// ThumbnailStrip

ThumbnailStrip::ThumbnailStrip(QObject *parent)
    : QObject(parent)
{
    /* Not for each pause of a quick play/pause */
    m_denseDelay.setSingleShot(true);
    m_denseDelay.setInterval(1000);
    connect(&m_denseDelay, &QTimer::timeout, this, &ThumbnailStrip::tryDensePass);
}

ThumbnailStrip::~ThumbnailStrip()
{
    stop();
}

void ThumbnailStrip::stop()
{
    if (!m_process)
        return;
    auto *process = std::exchange(m_process, nullptr);
    process->disconnect(this);
    struct RetiredStage {
        std::shared_ptr<void> lifetime;
        std::shared_ptr<QTemporaryDir> stage;
    };
    // Destruction order releases the stage before its cache lease.
    const RetiredStage retired{m_cacheLifetime, std::move(m_stage)};
    if (process->state() == QProcess::NotRunning)
    {
        process->deleteLater();
        return;
    }
    // The view can go away before QProcess delivers its final signal.
    // Keep reaping it in the GUI thread without blocking the view.
    retireGuiMediaProcess(process);
    /* No second dense pass on the same disk and GPU before this one is gone */
    if (m_densePass)
    {
        m_denseExiting = process;
        auto complete = [this, process] {
            if (m_denseExiting == process)
                m_denseExiting = nullptr;
            tryDensePass();
        };
        connect(process, &QProcess::finished, this, complete);
        connect(process, &QProcess::errorOccurred, this, [complete](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
                complete();
        });
    }
    /* Keep private sheets alive until the old writer actually exits.
     * Changing media never waits for a process blocked on its input. */
    connect(process, &QProcess::finished, process, [process, retired] { process->deleteLater(); });
    connect(process, &QProcess::errorOccurred, process, [process, retired](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            process->deleteLater();
    });
    connect(process, &QProcess::readyReadStandardError, process, [process] { process->readAllStandardError(); });
    killMediaHelper(process);
}

void ThumbnailStrip::clear()
{
    ++m_loads;
    stop();
    m_denseWaiting = false;
    m_denseSoftware = false;
    /* New media or thumbnails turned back on while paused: the pause
     * has to settle again before the dense pass */
    if (m_denseAllowed)
        m_denseDelay.start();
    else
        m_denseDelay.stop();
    m_times.clear();
    m_path.clear();
    m_cacheDir.clear();
    m_sheetDir.clear();
    m_cacheLifetime.reset();
    if (m_ready)
    {
        m_ready = false;
        emit readyChanged();
    }
}

static QString denseDir(const QString &cacheDir)
{
    return QDir(cacheDir).filePath(QStringLiteral("dense"));
}

void ThumbnailStrip::load(const QString &path)
{
    clear();
    if (path.isEmpty())
        return;

    m_path = path;
    const quint64 load = ++m_loads;
    struct Source {
        PreviewCacheLocation cache;
        bool slow;
    };
    offThreadLatest(this, MediaTaskScope::Thumbnail, [path] {
        return Source{cacheDirFor(path, QStringLiteral("thumbnails-v2"), true),
                      slowToReadThrough(path)};
    }, [this](const Source &source) {
        m_slow = source.slow;
        if (!source.cache.directory.isEmpty())
        {
            m_cacheLifetime = source.cache.lifetime;
            loadFrom(source.cache.directory);
        }
    }, MediaTaskLane::Playback, [this, load] { return load == m_loads; });
}

static QString quickDir(const QString &cacheDir)
{
    return QDir(cacheDir).filePath(QStringLiteral("quick"));
}

static constexpr int quickFrameCount = 16;
static constexpr int quickSheetCells = 4;
static_assert(quickFrameCount % quickSheetCells == 0);

static QString quickRowsDir(const QString &cacheDir)
{
    return QDir(cacheDir).filePath(QStringLiteral("quick-rows"));
}

void ThumbnailStrip::loadFrom(const QString &dir)
{
    m_cacheDir = dir;
    if (readIndex(denseDir(m_cacheDir)))
    {
        m_ready = true;
        emit readyChanged();
        return;
    }
    if (readIndex(QDir(m_cacheDir).filePath(QStringLiteral("key"))))
    {
        m_ready = true;
        emit readyChanged();
        if (!m_keyFramesOnly && !m_slow)
            startDensePass();
        return;
    }
    if (readIndex(quickRowsDir(m_cacheDir), quickSheetCells) || readIndex(quickDir(m_cacheDir)))
    {
        m_ready = true;
        emit readyChanged();
        if (!m_slow)
            startPass(false);
        return;
    }
    if (m_duration > 0.)
        startQuickPass();
    else if (!m_slow)
        startPass(false);
}

bool ThumbnailStrip::beginStage(const QString &cacheDir)
{
    m_stage = std::make_shared<QTemporaryDir>(QDir(cacheDir).filePath(QStringLiteral("staging-XXXXXX")));
    m_logLine.clear();
    m_decodedTimes.clear();
    m_badIndex = false;
    return m_stage->isValid();
}

void ThumbnailStrip::startQuickPass()
{
    const QString ffmpeg = findTool(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty())
        return;
    if (!beginStage(m_cacheDir))
        return;

    m_quickTimes.clear();
    for (int i = 0; i < quickFrameCount; ++i)
        m_quickTimes.push_back(m_duration * (i + 0.5) / quickFrameCount);
    startQuickBatch(ffmpeg, 0);
}

void ThumbnailStrip::startQuickBatch(const QString &ffmpeg, int batch)
{
    /* Each seek needs its own decoder and frame buffers. Finish one row
     * before opening more inputs, even for very large source frames. */
    m_quickBatch = batch;
    m_densePass = false;
    m_decodedTimes.clear();
    m_logLine.clear();
    QStringList args = { QStringLiteral("-hide_banner"), QStringLiteral("-nostdin"),
                         QStringLiteral("-y"), QStringLiteral("-loglevel"), QStringLiteral("info"),
                         QStringLiteral("-filter_complex_threads"), QStringLiteral("1") };
    QString graph;
    for (int i = 0; i < quickSheetCells; ++i)
    {
        const double t = m_quickTimes[batch * quickSheetCells + i];
        args << QStringLiteral("-threads") << QStringLiteral("1")
             << QStringLiteral("-noaccurate_seek") << QStringLiteral("-skip_frame") << QStringLiteral("nokey")
             << QStringLiteral("-ss") << QString::number(t, 'f', 2)
             << QStringLiteral("-i") << m_path;
        graph += QStringLiteral("[%1:V:0]trim=end_frame=1,setpts=PTS-STARTPTS,"
                                "scale=%2:%3:force_original_aspect_ratio=decrease,"
                                "pad=%2:%3:(ow-iw)/2:(oh-ih)/2,setsar=1[v%1];")
                     .arg(i).arg(cellWidth).arg(cellHeight);
    }
    for (int i = 0; i < quickSheetCells; ++i)
        graph += QStringLiteral("[v%1]").arg(i);
    graph += QStringLiteral("concat=n=%1:v=1:a=0,showinfo,tile=%1x1").arg(quickSheetCells);
    const QString sheet = QStringLiteral("sheet-%1.jpg").arg(batch + 1, 3, 10, QLatin1Char('0'));
    args << QStringLiteral("-filter_complex") << graph
         << QStringLiteral("-frames:v") << QStringLiteral("1")
         << QStringLiteral("-q:v") << QStringLiteral("6")
         << QDir(m_stage->path()).filePath(sheet);

    m_process = watched(new GuiMediaProcess(this));
    m_process->setProgram(ffmpeg);
    m_process->setArguments(args);
    inBackground(m_process, false);
    m_process->setStandardOutputFile(QProcess::nullDevice());
    if (!preview_stage_producer::starting(m_stage->path()))
    {
        delete m_process;
        m_process = nullptr;
        m_stage.reset();
        return;
    }
    // The retiring QProcess keeps the stage until its actual exit. These
    // self-context callbacks survive disconnecting the old view.
    auto *producer = m_process;
    const auto stage = m_stage;
    connect(producer, &QProcess::started, producer, [producer, stage] {
        preview_stage_producer::started(stage->path(), producer->processId());
    });
    connect(producer, &QProcess::finished, producer, [stage] {
        preview_stage_producer::finished(stage->path());
    });
    // Shared shutdown blocks completion signals to protect the disappearing
    // view; persist the marker only after this actual producer was reaped.
    static_cast<GuiMediaProcess *>(producer)->setShutdownReapedHook([stage] {
        preview_stage_producer::finished(stage->path());
    });
    connect(m_process, &QProcess::readyReadStandardError, this, &ThumbnailStrip::readProcessLog);
    connect(m_process, &QProcess::finished, this, &ThumbnailStrip::onFinished);
    startMediaHelper(*m_process);
}

void ThumbnailStrip::startDensePass()
{
    m_denseWaiting = true;
    tryDensePass();
}

void ThumbnailStrip::tryDensePass()
{
    if (!m_denseWaiting || !m_denseAllowed || m_denseDelay.isActive() || m_process
            || m_denseExiting || m_cacheDir.isEmpty() || m_path.isEmpty())
        return;
    m_denseWaiting = false;
    startPass(true);
}

void ThumbnailStrip::setDenseAllowed(bool allowed)
{
    if (allowed == m_denseAllowed)
        return;
    m_denseAllowed = allowed;
    if (allowed)
        m_denseDelay.start(); /* then tryDensePass() */
    else
    {
        m_denseDelay.stop();
        if (m_process && m_densePass)
        {
            /* Started over when allowed again: what it wrote is in its stage */
            stop();
            m_denseWaiting = true;
        }
    }
}

void ThumbnailStrip::startPass(bool dense)
{
    const QString ffmpeg = findTool(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty())
        return;

    if (!beginStage(m_cacheDir))
        return;
    const QString dir = m_stage->path();
    const double spacing = std::max(dense ? denseSpacing : keySpacing,
                                    m_duration > 0. ? m_duration / (thumbnailIndexLimit - 1.) : 0.);

    /* At most one frame per spacing, letterboxed into equal cells; showinfo
     * logs each kept frame's time in the same order as the cells */
    const QString filters = QStringLiteral(
        "select='isnan(prev_selected_t)+gte(t-prev_selected_t,%1)',"
        "scale=%2:%3:force_original_aspect_ratio=decrease,"
        "pad=%2:%3:(ow-iw)/2:(oh-ih)/2,showinfo,tile=%4x%5")
        .arg(spacing)
        .arg(cellWidth).arg(cellHeight).arg(columns).arg(rows);

    QStringList args = { QStringLiteral("-hide_banner"), QStringLiteral("-nostdin"),
                         QStringLiteral("-y"), QStringLiteral("-loglevel"), QStringLiteral("info") };
    if (dense)
        /* Every frame is decoded, so it runs only while the video is not
         * playing: let the GPU do it where it can, and else on two cores.
         * On Windows "auto" picks a path that keeps twice the memory and
         * CPU of D3D11 (4K: 760 MB against 400) */
    {
        if (!m_denseSoftware)
            args << QStringLiteral("-hwaccel")
#ifdef _WIN32
                 << QStringLiteral("d3d11va");
#else
                 << QStringLiteral("auto");
#endif
        args << QStringLiteral("-threads") << QStringLiteral("2");
    }
    else
        /* Key frames only: no real decoding, ready in a moment */
        args << QStringLiteral("-skip_frame") << QStringLiteral("nokey");
    args << QStringLiteral("-i") << m_path << QStringLiteral("-map") << QStringLiteral("0:V:0")
         << QStringLiteral("-an") << QStringLiteral("-sn")
         << QStringLiteral("-vf") << filters
         << QStringLiteral("-fps_mode") << QStringLiteral("vfr")
         << QStringLiteral("-q:v") << QStringLiteral("5")
         << QStringLiteral("-frames:v") << QString::number(thumbnailIndexLimit / (columns * rows))
         << QDir(dir).filePath(QStringLiteral("sheet-%03d.jpg"));

    m_densePass = dense;
    m_quickBatch = -1;
    m_process = watched(new GuiMediaProcess(this));
    m_process->setProgram(ffmpeg);
    m_process->setArguments(args);
    /* The preview should never slow playback down */
    inBackground(m_process, false);
    m_process->setStandardOutputFile(QProcess::nullDevice());
    if (!preview_stage_producer::starting(m_stage->path()))
    {
        delete m_process;
        m_process = nullptr;
        m_stage.reset();
        return;
    }
    // The retiring QProcess keeps the stage until its actual exit. These
    // self-context callbacks survive disconnecting the old view.
    auto *producer = m_process;
    const auto stage = m_stage;
    connect(producer, &QProcess::started, producer, [producer, stage] {
        preview_stage_producer::started(stage->path(), producer->processId());
    });
    connect(producer, &QProcess::finished, producer, [stage] {
        preview_stage_producer::finished(stage->path());
    });
    // Shared shutdown blocks completion signals to protect the disappearing
    // view; persist the marker only after this actual producer was reaped.
    static_cast<GuiMediaProcess *>(producer)->setShutdownReapedHook([stage] {
        preview_stage_producer::finished(stage->path());
    });
    connect(m_process, &QProcess::readyReadStandardError, this, &ThumbnailStrip::readProcessLog);
    connect(m_process, &QProcess::finished, this, &ThumbnailStrip::onFinished);
    startMediaHelper(*m_process);
}

bool ThumbnailStrip::readIndex(const QString &dir, int cellsPerSheet)
{
    const auto times = readThumbnailIndex(dir, cellsPerSheet);
    if (times.isEmpty())
        return false;
    if (cellsPerSheet == quickSheetCells)
    {
        if (times.size() != quickFrameCount)
            return false;
        // The index reader has checked the first and last sheets already.
        const QDir sheets(dir);
        for (int sheet = 2; sheet < quickFrameCount / quickSheetCells; ++sheet)
            if (!thumbnailSheetExists(sheets, sheet))
                return false;
    }
    m_times = times;
    m_sheetDir = dir;
    m_cellsPerSheet = cellsPerSheet;
    return true;
}

void ThumbnailStrip::readProcessLog()
{
    static const QRegularExpression ptsTime(QStringLiteral("Parsed_showinfo.*pts_time:\\s*(\\S+)"));
    const QByteArray chunk = m_process->readAllStandardError();
    if (m_badIndex)
        return;
    qsizetype start = 0;
    while (start < chunk.size())
    {
        const qsizetype eol = chunk.indexOf('\n', start);
        const qsizetype end = eol < 0 ? chunk.size() : eol;
        if (end - start > 16384 - m_logLine.size())
        {
            m_badIndex = true;
            m_logLine.clear();
            return;
        }
        m_logLine.append(chunk.constData() + start, end - start);
        if (eol < 0)
            return;
        if (const auto match = ptsTime.match(QString::fromLatin1(m_logLine)); match.hasMatch())
        {
            bool ok = false;
            const double time = match.captured(1).toDouble(&ok);
            if (!ok || !std::isfinite(time) || m_decodedTimes.size() >= thumbnailIndexLimit)
            {
                m_badIndex = true;
                return;
            }
            m_decodedTimes.push_back(time);
        }
        m_logLine.clear();
        start = eol + 1;
    }
}

void ThumbnailStrip::onFinished(int exitCode, QProcess::ExitStatus status)
{
    const quint64 load = m_loads;
    readProcessLog();
    const QString program = mediaHelperProgram(*m_process);
    m_process->deleteLater();
    m_process = nullptr;
    const bool quick = m_quickBatch >= 0;
    const bool success = !m_badIndex && status == QProcess::NormalExit && exitCode == 0
                         && (!quick || m_decodedTimes.size() == quickSheetCells);
    if (quick && success && (m_quickBatch + 1) * quickSheetCells < quickFrameCount)
    {
        startQuickBatch(program, m_quickBatch + 1);
        return;
    }

    const auto stage = std::move(m_stage);
    const bool dense = m_densePass;
    m_quickBatch = -1;
    const QString dir = quick ? quickRowsDir(m_cacheDir) : dense ? denseDir(m_cacheDir)
                      : QDir(m_cacheDir).filePath(QStringLiteral("key"));

    const auto &times = quick ? m_quickTimes : m_decodedTimes;
    const int cells = quick ? quickSheetCells : columns * rows;
    if (stage && success && writeThumbnailIndex(stage->path(), times, cells))
    {
        /* Stage and cache live on the same volume. Other windows may have
         * prepared the same pass; the first complete cache wins. */
        QLockFile lock(dir + QStringLiteral(".lock"));
        if (lock.tryLock(0) && !readIndex(dir, cells))
        {
            // A directory without a complete index is never used by a reader.
            if (QFileInfo::exists(dir) && !QFileInfo(dir).isSymLink())
            {
                QTemporaryDir corrupt(QDir(m_cacheDir).filePath(QStringLiteral("corrupt-XXXXXX")));
                if (corrupt.isValid())
                    QDir().rename(dir, corrupt.filePath(QStringLiteral("entry")));
            }
            if (QDir().rename(stage->path(), dir))
            {
                stage->setAutoRemove(false);
                QFile::remove(preview_stage_producer::marker(dir));
            }
        }
        if (readIndex(dir, cells))
        {
            PreviewCacheGeneration::touch(m_cacheDir);
            m_ready = true;
            emit readyChanged();
        }
    }
    if (load != m_loads)
        return;
    if (quick && !m_slow)
        startPass(false);
    else if (!quick && !dense && !m_keyFramesOnly && status == QProcess::NormalExit && exitCode == 0)
        startDensePass();
    else if (dense && !success && !m_denseSoftware)
    {
        /* Not every graphics card decodes every codec: once without it */
        m_denseSoftware = true;
        startDensePass();
    }
}

QVariantMap ThumbnailStrip::frameNumber(int index) const
{
    if (!m_ready || m_times.isEmpty())
        return {};
    const qsizetype count = m_times.size();
    return frameAt(m_times[((index % count) + count) % count]);
}

QVariantMap ThumbnailStrip::frameAt(double seconds) const
{
    if (!m_ready || m_times.isEmpty())
        return {};

    /* The last thumbnail at or before the asked time */
    auto it = std::upper_bound(m_times.cbegin(), m_times.cend(), seconds);
    const qsizetype i = it == m_times.cbegin() ? 0 : (it - m_times.cbegin()) - 1;

    const int perSheet = m_cellsPerSheet;
    const int cell = int(i % perSheet);
    const QString sheet = QDir(m_sheetDir).filePath(
        QStringLiteral("sheet-%1.jpg").arg(int(i / perSheet) + 1, 3, 10, QLatin1Char('0')));
    return {
        { QStringLiteral("source"), QUrl::fromLocalFile(sheet).toString() },
        { QStringLiteral("x"), (cell % columns) * cellWidth },
        { QStringLiteral("y"), (cell / columns) * cellHeight },
        { QStringLiteral("width"), cellWidth },
        { QStringLiteral("height"), cellHeight },
        { QStringLiteral("time"), m_times[i] },
    };
}

}
