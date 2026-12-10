// SPDX-License-Identifier: GPL-2.0-or-later

#include "clip_smart.hpp"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QProcess>

#include <algorithm>
#include <cmath>
#include <optional>

namespace terrikon
{
namespace
{
constexpr qint64 Million = 1000000;
constexpr qsizetype ProbeLimit = 24 * 1024 * 1024;
constexpr qint64 PacketSizeLimit = 32 * 1024 * 1024;

struct Packet
{
    qint64 pts = 0;
    std::optional<qint64> dts;
    qint64 duration = 0;
    qint64 offset = -1;
    qint64 size = 0;
    qsizetype ordinal = 0;
    bool key = false;
};

QString timestamp(qint64 micros)
{
    return QString::number(double(micros) / Million, 'f', 6);
}

std::optional<qint64> micros(const QByteArray &number)
{
    bool ok = false;
    const double seconds = number.toDouble(&ok);
    if (!ok || !std::isfinite(seconds) || std::abs(seconds) > 30 * 86400.)
        return std::nullopt;
    return qRound64(seconds * Million);
}

SmartClip failure(const char *reason)
{
    SmartClip result;
    result.error = QStringLiteral("%1 Choose keyframe-only Original or an exact re-encode.")
                       .arg(QString::fromUtf8(reason));
    return result;
}

QByteArray probe(const QString &program, const QStringList &args)
{
    QProcess process;
    process.setProgram(program);
    process.setArguments(QStringList{QStringLiteral("-v"), QStringLiteral("error")} + args);
    process.setProcessChannelMode(QProcess::SeparateChannels);
    QElapsedTimer clock;
    clock.start();
    process.start(QIODevice::ReadOnly);
    if (!process.waitForStarted(1500))
        return {};
    QByteArray out;
    while (process.state() != QProcess::NotRunning && clock.elapsed() < 9000)
    {
        process.waitForReadyRead(120);
        out += process.readAllStandardOutput();
        process.readAllStandardError();
        if (out.size() > ProbeLimit)
            break;
    }
    out += process.readAllStandardOutput();
    if (process.state() != QProcess::NotRunning)
    {
        process.kill();
        process.waitForFinished(500);
        return {};
    }
    if (out.size() > ProbeLimit || process.exitStatus() != QProcess::NormalExit || process.exitCode())
        return {};
    return out;
}

bool isIdr(QFile &input, const Packet &packet, int lengthBytes)
{
    if (!packet.key || packet.offset < 0 || packet.size <= lengthBytes
        || packet.size > PacketSizeLimit || !input.seek(packet.offset))
        return false;
    // Inspect AVCC length-prefixed NAL units at their checked container offsets.
    // An ffprobe key flag alone does not establish a closed random-access point.
    qint64 left = packet.size;
    for (unsigned n = 0; n < 64 && left > lengthBytes; ++n)
    {
        const auto prefix = input.read(lengthBytes);
        if (prefix.size() != lengthBytes)
            return false;
        quint32 size = 0;
        for (const unsigned char b : prefix)
            size = (size << 8) | b;
        left -= lengthBytes;
        if (size == 0 || size > left)
            return false;
        char header;
        if (!input.getChar(&header))
            return false;
        const unsigned type = static_cast<unsigned char>(header) & 31;
        if (type >= 1 && type <= 5)
            return type == 5;
        if (!input.seek(input.pos() + size - 1))
            return false;
        left -= size;
    }
    return false;
}

QList<Packet> readPackets(const QByteArray &data)
{
    QList<Packet> result;
    for (const auto &line : data.split('\n'))
    {
        if (line.isEmpty())
            continue;
        Packet packet;
        packet.ordinal = result.size();
        bool havePts = false, good = true;
        for (const auto &field : line.split('|'))
        {
            if (field.startsWith("pts_time="))
            {
                const auto pos = micros(field.mid(9));
                havePts = pos.has_value();
                if (pos)
                    packet.pts = *pos;
            }
            else if (field.startsWith("dts_time="))
                packet.dts = micros(field.mid(9));
            else if (field.startsWith("duration_time="))
                packet.duration = micros(field.mid(14)).value_or(0);
            else if (field.startsWith("pos="))
            {
                bool ok = false;
                packet.offset = field.mid(4).toLongLong(&ok);
                good &= ok;
            }
            else if (field.startsWith("size="))
            {
                bool ok = false;
                packet.size = field.mid(5).toLongLong(&ok);
                good &= ok;
            }
            else if (field.startsWith("flags="))
                packet.key = field.mid(6).startsWith('K');
        }
        // Empty side data lines contain no primary packet fields.
        if (!havePts || !good)
            return {};
        result.push_back(packet);
    }
    return result;
}

QString srtTime(qint64 microseconds)
{
    const auto ms = microseconds / 1000;
    return QStringLiteral("%1:%2:%3,%4").arg(ms / 3600000, 2, 10, QLatin1Char('0'))
        .arg(ms / 60000 % 60, 2, 10, QLatin1Char('0'))
        .arg(ms / 1000 % 60, 2, 10, QLatin1Char('0'))
        .arg(ms % 1000, 3, 10, QLatin1Char('0'));
}

// MP4 timed text starts with a big-endian two-byte UTF-8 length. Clip the
// real cue interval, including lines already displayed at the clip's start;
// seeking the subtitle input alongside the audio would silently drop them.
bool buildSubtitles(const QString &ffprobe, const QString &input, QFile &source,
                    const QDir &dir, const QMap<int, QString> &languages,
                    qint64 start, qint64 end, SmartClip &result)
{
    if (languages.isEmpty())
        return true;
    const auto data = QJsonDocument::fromJson(probe(ffprobe, {
        QStringLiteral("-select_streams"), QStringLiteral("s"),
        QStringLiteral("-read_intervals"), QStringLiteral("0%") + timestamp(end + Million),
        QStringLiteral("-show_packets"), QStringLiteral("-show_entries"),
        QStringLiteral("packet=stream_index,pts_time,duration_time,size,pos"),
        QStringLiteral("-of"), QStringLiteral("json"), input}));
    if (!data.isObject())
        return false;
    QMap<int, QByteArray> files;
    QMap<int, int> counters;
    for (const auto &entry : data.object().value(QStringLiteral("packets")).toArray())
    {
        const auto p = entry.toObject();
        const int id = p.value(QStringLiteral("stream_index")).toInt(-1);
        if (!languages.contains(id))
            continue;
        const auto time = micros(p.value(QStringLiteral("pts_time")).toString().toLatin1());
        const auto duration = micros(p.value(QStringLiteral("duration_time")).toString().toLatin1());
        bool sizeOk = false, offsetOk = false;
        const auto size = p.value(QStringLiteral("size")).toString().toLongLong(&sizeOk);
        const auto offset = p.value(QStringLiteral("pos")).toString().toLongLong(&offsetOk);
        if (sizeOk && size == 2)
            continue; // Empty text sample clears the previous caption.
        if (!time || !duration)
            return false;
        const auto in = std::max(start, *time), out = std::min(end, *time + *duration);
        if (out - in < 1000)
            continue;
        if (!sizeOk || !offsetOk || size < 2 || size > 128 * 1024 || offset < 0 || !source.seek(offset))
            return false;
        const auto packet = source.read(size);
        if (packet.size() != size)
            return false;
        const auto n = (quint16(static_cast<unsigned char>(packet[0])) << 8)
                        | quint16(static_cast<unsigned char>(packet[1]));
        if (n > size - 2)
            return false;
        QStringList lines;
        const auto text = QString::fromUtf8(packet.constData() + 2, n);
        for (const auto &line : text.split(QLatin1Char('\n')))
            if (!line.trimmed().isEmpty())
                lines << line.trimmed();
        if (lines.isEmpty())
            continue;

        auto &file = files[id];
        file += QByteArray::number(++counters[id]) + '\n' + srtTime(in - start).toLatin1()
              + " --> " + srtTime(out - start).toLatin1() + '\n'
              + lines.join(QLatin1Char('\n')).toUtf8() + "\n\n";
    }
    for (auto it = files.cbegin(); it != files.cend(); ++it)
    {
        const auto path = dir.filePath(QStringLiteral("subtitle-%1.srt").arg(it.key()));
        QFile output(path);
        if (!output.open(QIODevice::WriteOnly | QIODevice::NewOnly) ||
            output.write(it.value()) != it.value().size() || !output.flush())
            return false;
        result.subtitleFiles << path;
        result.subtitleLanguages << languages.value(it.key());
    }
    return true;
}

QStringList encoding(const QJsonObject &video)
{
    const auto type = video.value(QStringLiteral("profile")).toString();
    const auto profiles = QMap<QString, QString>{
        {QStringLiteral("Baseline"), QStringLiteral("baseline")},
        {QStringLiteral("Constrained Baseline"), QStringLiteral("baseline")},
        {QStringLiteral("Main"), QStringLiteral("main")},
        {QStringLiteral("High"), QStringLiteral("high")},
    };
    if (!profiles.contains(type))
        return {};
    const auto level = video.value(QStringLiteral("level")).toInt();
    if (level < 10 || level > 62)
        return {};
    QStringList args{QStringLiteral("-c:v"), QStringLiteral("libx264"),
        QStringLiteral("-profile:v"), profiles.value(type),
        QStringLiteral("-level:v"), QStringLiteral("%1.%2").arg(level / 10).arg(level % 10),
        QStringLiteral("-preset"), QStringLiteral("fast"),
        QStringLiteral("-crf"), QStringLiteral("16"),
        QStringLiteral("-pix_fmt"), video.value(QStringLiteral("pix_fmt")).toString(),
        QStringLiteral("-bf"), QString::number(std::clamp(video.value(QStringLiteral("has_b_frames")).toInt(), 0, 3)),
        QStringLiteral("-x264-params"), QStringLiteral("repeat-headers=1:open-gop=0:scenecut=0"),
        QStringLiteral("-fps_mode"), QStringLiteral("passthrough"), QStringLiteral("-enc_time_base"),
        QStringLiteral("1:90000")};
    const std::pair<const char *, const char *> color[] = {
        {"color_space", "-colorspace"}, {"color_transfer", "-color_trc"},
        {"color_primaries", "-color_primaries"}, {"color_range", "-color_range"}
    };
    for (const auto &[name, option] : color)
    {
        const auto value = video.value(QLatin1String(name)).toString();
        if (!value.isEmpty() && value != QLatin1String("unknown") && value != QLatin1String("reserved"))
            args << QLatin1String(option) << value;
    }
    return args;
}
} // namespace

SmartClip planSmartClip(const QString &ffprobe, const QString &input,
                        const QString &staging, double from, double to)
{
    if (ffprobe.isEmpty())
        return failure("Exact copying needs ffprobe.");
    if (!std::isfinite(from) || !std::isfinite(to) || from < 0 || from >= to || to > 30 * 86400.)
        return failure("Invalid clip range.");
    const auto meta = QJsonDocument::fromJson(probe(ffprobe,
        {QStringLiteral("-show_entries"),
         QStringLiteral("format=format_name,start_time:stream=index,codec_type,codec_name,profile,"
                        "level,pix_fmt,width,height,field_order,has_b_frames,nal_length_size,"
                        "color_space,color_transfer,color_primaries,color_range:stream_side_data=rotation:"
                        "stream_disposition=attached_pic:stream_tags=language"),
         QStringLiteral("-of"), QStringLiteral("json"), input})).object();
    const auto format = meta.value(QStringLiteral("format")).toObject();
    const auto offset = micros(format.value(QStringLiteral("start_time")).toString().toLatin1());
    if (!format.value(QStringLiteral("format_name")).toString().split(QLatin1Char(',')).contains(QStringLiteral("mp4"))
        || !offset || std::abs(*offset) > 1)
        return failure("Exact copying currently supports zero-based MP4 or MOV recordings.");
    QJsonObject video;
    QMap<int, QString> subtitles;
    for (const auto &entry : meta.value(QStringLiteral("streams")).toArray())
    {
        const auto stream = entry.toObject();
        const auto type = stream.value(QStringLiteral("codec_type")).toString();
        if (type == QLatin1String("video") && !stream.value(QStringLiteral("disposition")).toObject()
                .value(QStringLiteral("attached_pic")).toInt() && video.isEmpty())
            video = stream;
        if (type == QLatin1String("subtitle"))
        {
            if (stream.value(QStringLiteral("codec_name")) != QJsonValue(QStringLiteral("mov_text")))
                return failure("Exact copying does not yet support this subtitle format.");
            subtitles.insert(stream.value(QStringLiteral("index")).toInt(), stream
                .value(QStringLiteral("tags")).toObject().value(QStringLiteral("language")).toString());
        }
    }
    const auto pixels = video.value(QStringLiteral("pix_fmt")).toString();
    const auto field = video.value(QStringLiteral("field_order")).toString();
    const auto lengthBytes = video.value(QStringLiteral("nal_length_size")).toString().toInt();
    const auto encode = encoding(video);
    if (video.value(QStringLiteral("codec_name")) != QJsonValue(QStringLiteral("h264"))
        || (pixels != QLatin1String("yuv420p") && pixels != QLatin1String("yuvj420p"))
        || (!field.isEmpty() && field != QLatin1String("progressive"))
        || lengthBytes < 1 || lengthBytes > 4 || encode.isEmpty()
        || !video.value(QStringLiteral("side_data_list")).toArray().isEmpty())
        return failure("Exact copying requires unrotated, progressive, 8-bit H.264.");

    const qint64 start = qRound64(from * Million), end = qRound64(to * Million);
    const auto interval = timestamp(std::max(qint64(0), start - Million)) + QLatin1Char('%')
                          + timestamp(end + 2 * Million);
    auto decode = readPackets(probe(ffprobe,
        {QStringLiteral("-select_streams"), QString::number(video.value(QStringLiteral("index")).toInt()),
         QStringLiteral("-read_intervals"), interval, QStringLiteral("-show_packets"),
         QStringLiteral("-show_entries"), QStringLiteral("packet=pts_time,dts_time,duration_time,pos,size,flags"),
         QStringLiteral("-of"), QStringLiteral("compact=p=0:nk=0"), input}));
    if (decode.isEmpty())
        return failure("Could not read the input video packet index.");
    auto display = decode;
    std::sort(display.begin(), display.end(), [](const Packet &a, const Packet &b) { return a.pts < b.pts; });
    if (std::adjacent_find(display.cbegin(), display.cend(),
        [](const Packet &a, const Packet &b) { return a.pts == b.pts; }) != display.cend())
        return failure("The video has overlapping frame timestamps.");
    const auto at = [&](qint64 position) {
        return std::lower_bound(display.cbegin(), display.cend(), position,
                                [](const Packet &p, qint64 pt) { return p.pts < pt; });
    };
    const auto first = at(start);
    const auto stop = at(end);
    if (first == stop)
        return failure("No video frame lies in the selected interval.");
    const auto endOfClip = stop != display.cend() ? stop->pts : display.back().pts + display.back().duration;
    if (endOfClip <= (stop - 1)->pts)
        return failure("The last frame has no usable duration.");

    QFile stream(input);
    if (!stream.open(QIODevice::ReadOnly))
        return failure("Could not check independent H.264 splice points.");
    const auto idr = [&](const Packet &packet) { return isIdr(stream, packet, lengthBytes); };
    auto copyFirst = std::find_if(first, stop, idr);
    auto copyStop = stop;
    if (copyStop == display.cend() || !idr(*copyStop))
    {
        while (copyStop != copyFirst)
        {
            --copyStop;
            if (idr(*copyStop))
                break;
        }
    }
    if (copyFirst != copyStop)
    {
        // IDR packets must also bound exactly the same displayed pictures in
        // decode order. Reject streams with leading cross-boundary B pictures.
        const auto a = copyFirst->ordinal;
        const auto b = copyStop->ordinal;
        if (a >= b || !copyFirst->dts || !copyStop->dts || *copyFirst->dts >= *copyStop->dts
            || b - a != copyStop - copyFirst ||
            !std::all_of(decode.cbegin() + a, decode.cbegin() + b, [&](const Packet &p) {
                return p.pts >= copyFirst->pts && p.pts < copyStop->pts;
            }))
            copyStop = copyFirst;
    }

    SmartClip result;
    result.start = double(first->pts) / Million;
    result.length = double(endOfClip - first->pts) / Million;
    result.frames = stop - first;
    result.presentation.reserve(result.frames);
    for (auto packet = first; packet != stop; ++packet)
        result.presentation.append(packet->pts - first->pts);
    result.copiedFrames = copyStop - copyFirst;
    const double step = (endOfClip - first->pts) / double(result.frames);
    // Independent TS parts start with different reorder delays (even a
    // one-frame encoded head can have none). A single monotonic decode
    // clock keeps the MP4 sample durations correct, while CTS retains the
    // original, possibly variable, picture times. Budget a whole encoder
    // B-frame group for edges and inspect the actual copied packet order.
    const qsizetype copyIndex = copyFirst - first;
    const auto reordered = std::clamp(video.value(QStringLiteral("has_b_frames")).toInt(), 0, 3);
    double lead = 0.;
    for (qsizetype n = 0; n < result.frames; ++n)
    {
        qint64 earliest;
        if (n >= copyIndex && n < copyIndex + result.copiedFrames)
            earliest = decode[copyFirst->ordinal + n - copyIndex].pts - first->pts;
        else
        {
            const qsizetype segmentStart = !result.copiedFrames || n < copyIndex ? 0 : copyIndex + result.copiedFrames;
            earliest = result.presentation[std::max(segmentStart, n - reordered - 1)];
        }
        lead = std::max(lead, n * step - earliest);
    }
    if (lead > 2 * Million)
        return failure("The video has a large discontinuity in frame timing.");
    result.decodeLead = (lead + step + 1000.) / Million;
    const QDir dir(staging);
    if (!buildSubtitles(ffprobe, input, stream, dir, subtitles, first->pts, endOfClip, result))
        return failure("Could not preserve the timing of the text subtitles.");
    QByteArray concat("ffconcat version 1.0\n");
    const auto append = [&](auto begin, auto finish, bool copy) {
        if (begin == finish)
            return;
        const qint64 duration = (finish == stop ? endOfClip : finish->pts) - begin->pts;
        if (duration <= 0)
            return;
        const auto name = QStringLiteral("video-%1.ts").arg(result.passes.size());
        QStringList args{QStringLiteral("-hide_banner"), QStringLiteral("-nostdin"),
            QStringLiteral("-n"), QStringLiteral("-loglevel"), QStringLiteral("error"),
            QStringLiteral("-progress"), QStringLiteral("pipe:1"), QStringLiteral("-nostats")};
        if (copy)
        {
            // Input seek is only a fast way to start reading. With reorder
            // delay, especially VFR, it can land on an earlier key packet.
            // Keep the exact decode interval with a no-modification packet
            // filter, then normalize PTS and DTS together at the splice.
            const auto seek = std::max(qint64(0), begin->pts - Million);
            args << QStringLiteral("-copyts") << QStringLiteral("-ss") << timestamp(seek)
                 << QStringLiteral("-t") << timestamp(finish->pts - seek + Million)
                 << QStringLiteral("-i") << input << QStringLiteral("-map") << QStringLiteral("0:V:0")
                 << QStringLiteral("-an") << QStringLiteral("-c:v") << QStringLiteral("copy")
                 << QStringLiteral("-bsf:v")
                 << QStringLiteral("noise=amount=0:drop='lt(dts*tb,%1-0.000002)+gte(dts*tb,%2-0.000002)',"
                                   "h264_mp4toannexb,setts=pts=PTS-%3/TB:dts=DTS-%3/TB")
                        .arg(timestamp(*begin->dts), timestamp(*finish->dts), timestamp(begin->pts));
        }
        else
            args << QStringLiteral("-ss") << timestamp(std::max(qint64(0), begin->pts - 1))
                 << QStringLiteral("-noautorotate") << QStringLiteral("-i") << input
                 << QStringLiteral("-map") << QStringLiteral("0:V:0") << QStringLiteral("-an")
                 << QStringLiteral("-frames:v") << QString::number(finish - begin) << encode;
        args << QStringLiteral("-f") << QStringLiteral("mpegts") << dir.filePath(name);
        result.passes.append({args, double(duration) / Million});
        concat += "file " + name.toLatin1() + "\nduration " + timestamp(duration).toLatin1() + "\n";
    };
    if (result.copiedFrames)
    {
        append(first, copyFirst, false);
        append(copyFirst, copyStop, true);
        append(copyStop, stop, false);
    }
    else
        append(first, stop, false);
    result.manifest = dir.filePath(QStringLiteral("parts.ffconcat"));
    QFile manifest(result.manifest);
    if (result.passes.isEmpty() || !manifest.open(QIODevice::WriteOnly | QIODevice::NewOnly)
        || manifest.write(concat) != concat.size() || !manifest.flush())
        return failure("Could not prepare the exact clip export.");
    return result;
}

QStringList smartClipMux(const SmartClip &selection, const QString &input,
                         QStringList audio, const QString &output)
{
    for (auto &arg : audio)
        arg.replace(QStringLiteral("0:a"), QStringLiteral("1:a"));
    QStringList args{QStringLiteral("-hide_banner"), QStringLiteral("-nostdin"),
        QStringLiteral("-n"), QStringLiteral("-loglevel"), QStringLiteral("error"),
        QStringLiteral("-progress"), QStringLiteral("pipe:1"), QStringLiteral("-nostats"),
        QStringLiteral("-f"), QStringLiteral("concat"), QStringLiteral("-safe"),
        QStringLiteral("1"), QStringLiteral("-i"), selection.manifest,
        QStringLiteral("-ss"), QString::number(selection.start, 'f', 6),
        QStringLiteral("-i"), input};
    for (const auto &file : selection.subtitleFiles)
        args << QStringLiteral("-i") << file;
    args << QStringLiteral("-t") << QString::number(selection.length, 'f', 6)
         << QStringLiteral("-map") << QStringLiteral("0:v:0") << QStringLiteral("-c:v")
         << QStringLiteral("copy") << QStringLiteral("-tag:v") << QStringLiteral("avc3")
         << QStringLiteral("-bsf:v")
         << QStringLiteral("setts=pts=PTS:dts=(N*%1-%2)/TB:duration=%1/TB")
               .arg(QString::number(selection.length / selection.frames, 'f', 12),
                    QString::number(selection.decodeLead, 'f', 9))
         << audio;
    for (qsizetype i = 0; i < selection.subtitleFiles.size(); ++i)
    {
        args << QStringLiteral("-map") << QStringLiteral("%1:s:0").arg(i + 2);
        if (i < selection.subtitleLanguages.size() && !selection.subtitleLanguages[i].isEmpty())
            args << QStringLiteral("-metadata:s:s:%1").arg(i)
                 << QStringLiteral("language=") + selection.subtitleLanguages[i];
    }
    if (!selection.subtitleFiles.isEmpty())
        args << QStringLiteral("-c:s") << QStringLiteral("mov_text");
    return args << QStringLiteral("-movflags") << QStringLiteral("+faststart") << output;
}

QString validateSmartClip(const QString &ffprobe, const QString &output,
                          const QList<qint64> &presentation, double duration)
{
    const auto actual = readPackets(probe(ffprobe, {QStringLiteral("-select_streams"), QStringLiteral("V:0"),
        QStringLiteral("-show_packets"), QStringLiteral("-show_entries"),
        QStringLiteral("packet=pts_time,dts_time,size,pos,flags"),
        QStringLiteral("-of"), QStringLiteral("compact=p=0:nk=0"), output}));
    if (actual.size() != presentation.size() || actual.isEmpty())
        return QStringLiteral("The exact clip has the wrong number of video frames. No file was published.");
    const auto length = micros(probe(ffprobe, {QStringLiteral("-select_streams"), QStringLiteral("V:0"),
        QStringLiteral("-show_entries"), QStringLiteral("stream=duration"), QStringLiteral("-of"),
        QStringLiteral("csv=p=0"), output}).trimmed());
    if (!length || std::abs(*length - qRound64(duration * Million)) > 2000)
        return QStringLiteral("The exact clip has the wrong duration. No file was published.");
    std::optional<qint64> lastDts;
    QList<qint64> sorted;
    sorted.reserve(actual.size());
    for (const auto &packet : actual)
    {
        if (!packet.dts || (lastDts && *lastDts >= *packet.dts))
            return QStringLiteral("The exact clip has invalid decoder timestamps. No file was published.");
        lastDts = packet.dts;
        sorted.push_back(packet.pts);
    }
    std::sort(sorted.begin(), sorted.end());
    for (qsizetype i = 0; i < sorted.size(); ++i)
        if (std::abs(sorted[i] - presentation[i]) > 1000)
            return QStringLiteral("The exact clip did not retain the selected frame timing. No file was published.");
    return {};
}

} // namespace terrikon
