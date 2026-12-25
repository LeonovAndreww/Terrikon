/*****************************************************************************
 * smart_clip.cpp: frame-accurate export with copied video between the cuts
 *****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *****************************************************************************/

#include "smart_clip.hpp"
#include "clip_audio.hpp"
#include "ffmpeg_errors.hpp"

#ifdef TERRIKON_SMART_CLIP_AVFORMAT

#include "smart_clip_h264.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QProcess>
#include "media_helper_process.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
}

#include <algorithm>
#include <climits>
#include <cmath>
#include <iterator>
#include <memory>
#include <numeric>
#include <optional>
#include <vector>

// As in qt.hpp, which would need the whole interface here
#define qtr(text) QObject::tr(text)

namespace terrikon {
namespace {

using namespace Qt::StringLiterals;
using Tick = int64_t;
constexpr AVRational microseconds{1, AV_TIME_BASE};

// What the user can do about a failure. The exact reason goes to the log.
enum class Problem
{
    Unsupported, Read, Write, Convert, Changed, Memory, StartFfmpeg, NoFrames, AudioTrack, Overlap, Cancelled
};

struct Failure
{
    Problem problem;
    QString detail; // no paths, no names from the media
};

QString failureText(Problem problem)
{
    switch (problem)
    {
    case Problem::Unsupported:
        return qtr("This video cannot be cut exactly. Choose Re-encode and try again.");
    case Problem::Read:
        return qtr("Could not read the video. Check that the file is available and not damaged.");
    case Problem::Write:
        return qtr("Could not write the clip. Check the free disk space and the access to the folder.");
    case Problem::Convert:
        return qtr("Could not prepare the clip. Choose Re-encode and try again.");
    case Problem::Changed:
        return qtr("The video file changed during the export. Try again.");
    case Problem::Memory:
        return qtr("Not enough memory for the clip. Close other programs and try again.");
    case Problem::StartFfmpeg:
        return qtr("Could not start FFmpeg. Check it in Tools > Components.");
    case Problem::NoFrames:
        return qtr("There are no video frames in the selected part. Choose a longer one.");
    case Problem::AudioTrack:
        return qtr("A selected audio track is not in the file. Choose the tracks again.");
    case Problem::Overlap:
        return qtr("Overlapping subtitle cues need an MKV output.");
    case Problem::Cancelled:
        break; // the exporter has its own text
    }
    return u"Cancelled."_s;
}

[[noreturn]] void fail(Problem problem, const QString &detail)
{
    throw Failure{problem, detail};
}

[[noreturn]] void unsupported(const QString &reason)
{
    fail(Problem::Unsupported, reason);
}

void check(int result, Problem problem, const QString &action)
{
    if (result >= 0)
        return;
    char error[AV_ERROR_MAX_STRING_SIZE];
    av_strerror(result, error, sizeof(error));
    fail(result == AVERROR(ENOMEM) ? Problem::Memory : problem,
         u"%1 (%2)"_s.arg(action, QString::fromUtf8(error)));
}

void checkCancelled(const SmartClipStatus &status)
{
    if (status.isCancelled())
        fail(Problem::Cancelled, {});
}

QByteArray avPath(const QString &path)
{
#ifdef _WIN32
    return QDir::toNativeSeparators(path).toUtf8();
#else
    return QFile::encodeName(path);
#endif
}

QByteArrayView bytes(const uint8_t *data, int size)
{
    return {reinterpret_cast<const char *>(data), size};
}

struct FreePacket
{
    void operator()(AVPacket *p) const { av_packet_free(&p); }
};
using Packet = std::unique_ptr<AVPacket, FreePacket>;

Packet makePacket()
{
    Packet packet(av_packet_alloc());
    if (!packet)
        check(AVERROR(ENOMEM), Problem::Memory, u"Could not allocate a media packet."_s);
    return packet;
}

struct CloseInput
{
    void operator()(AVFormatContext *format) const { avformat_close_input(&format); }
};

class Input
{
public:
    enum class Type { Normal, AllowEmpty, EncodedBoundary };

    Input(const QString &path, SmartClipStatus &status, Type type = Type::Normal) : m_status(status)
    {
        AVFormatContext *format = avformat_alloc_context();
        if (!format)
            check(AVERROR(ENOMEM), Problem::Memory, u"Could not allocate a media reader."_s);
        format->interrupt_callback = {
            [](void *opaque) -> int {
                return static_cast<SmartClipStatus *>(opaque)->isCancelled();
            }, &status
        };
        // All inputs here are user-selected local files or private work files.
        // Use an explicit file URL so a colon in the path is never a protocol.
        const QByteArray local = "file:" + avPath(QFileInfo(path).absoluteFilePath());
        AVDictionary *options = nullptr;
        if (type == Type::EncodedBoundary)
        {
            // The private encoder MP4 can give its last sample zero
            // duration. Apply its edit-list offset (needed for B pictures)
            // but do not discard packets based on that interim duration.
            const int option = av_dict_set(&options, "advanced_editlist", "0", 0);
            if (option < 0)
            {
                avformat_free_context(format);
                av_dict_free(&options);
                check(option, Problem::Read, u"Could not configure the boundary reader."_s);
            }
        }
        const int result = avformat_open_input(&format, local.constData(), nullptr, &options);
        av_dict_free(&options);
        m_format.reset(format);
        // FFmpeg may finish creating a subtitle or audio intermediate without
        // any samples in the interval. Matroska then has no cluster to open.
        if (type == Type::AllowEmpty && result == AVERROR_EOF)
            return;
        check(result, Problem::Read, u"Could not open the clip source or an intermediate file."_s);
        check(avformat_find_stream_info(format, nullptr), Problem::Read,
              u"Could not read the media streams."_s);
    }

    AVFormatContext *format() const { return m_format.get(); }

    AVStream *video() const
    {
        for (unsigned i = 0; i < format()->nb_streams; ++i)
        {
            AVStream *s = format()->streams[i];
            if (s->codecpar->codec_type == AVMEDIA_TYPE_VIDEO
                    && !(s->disposition & AV_DISPOSITION_ATTACHED_PIC))
                return s;
        }
        unsupported(u"Original export needs a video track."_s);
    }

    Tick origin() const
    {
        return format()->start_time == AV_NOPTS_VALUE ? 0 : format()->start_time;
    }

    bool seek(AVStream *stream, Tick timestamp)
    {
        return av_seek_frame(format(), stream->index, timestamp, AVSEEK_FLAG_BACKWARD) >= 0;
    }

    bool read(AVPacket *packet)
    {
        checkCancelled(m_status);
        av_packet_unref(packet);
        const int result = av_read_frame(format(), packet);
        if (result == AVERROR_EOF)
            return false;
        check(result, Problem::Read, u"Could not read a media packet."_s);
        return true;
    }

    bool readVideo(AVPacket *packet, int index)
    {
        while (read(packet))
            if (packet->stream_index == index)
                return true;
        return false;
    }

private:
    SmartClipStatus &m_status;
    std::unique_ptr<AVFormatContext, CloseInput> m_format;
};

QString timestamp(Tick time, AVRational base)
{
    return QString::number(av_rescale_q(time, base, microseconds)) + u"us"_s;
}

QString ffSeconds(double time)
{
    return QString::number(time, 'f', 6);
}

struct FramePacket
{
    Tick pts;
    Tick duration;
    AvcAccess access;
    bool discard;
    bool closedEntry;
    bool leadingReference;
};

struct Cut
{
    std::vector<FramePacket> packets;  // demux/decode order
    std::vector<Tick> frames;          // selected pictures, presentation order
    std::vector<size_t> copy;         // indices into packets, decode order
    std::optional<Tick> seekTo;       // repeat the same seek when remuxing
    size_t head = 0;
    size_t tail = 0;
    Tick end = 0;

    Tick start() const { return frames.front(); }
};

std::vector<FramePacket> scanVideo(Input &input, const AvcConfiguration &avc,
                                   Tick upper, SmartClipStatus &status)
{
    AVStream *stream = input.video();
    auto packet = makePacket();
    std::vector<FramePacket> packets;
    int accessPointsPastEnd = 0;
    Tick recovery = AV_NOPTS_VALUE;
    while (input.readVideo(packet.get(), stream->index))
    {
        if (packet->pts == AV_NOPTS_VALUE || (packet->flags & AV_PKT_FLAG_CORRUPT))
            unsupported(u"The video has missing timestamps or damaged packets."_s);
        auto access = AvcAccess::None;
        if (packet->flags & AV_PKT_FLAG_KEY)
            access = avcAccessPoint(bytes(packet->data, packet->size), avc.lengthSize());
        const bool discard = packet->flags & AV_PKT_FLAG_DISCARD;
        const auto payload = bytes(packet->data, packet->size);
        const bool closedEntry = access == AvcAccess::Idr
            || (access == AvcAccess::Recovery && !avcRefresh(payload, avc).isEmpty());
        if (access != AvcAccess::None)
            recovery = access == AvcAccess::Recovery ? packet->pts : AV_NOPTS_VALUE;
        bool leadingReference = false;
        if (recovery != AV_NOPTS_VALUE && packet->pts < recovery)
        {
            AvcNals nals(payload, avc.lengthSize());
            for (auto nal = nals.next(); !nal.isEmpty(); nal = nals.next())
                if (avcNalType(nal) == 1 && (quint8(nal[0]) & 0x60))
                    leadingReference = true;
        }
        packets.push_back({packet->pts, packet->duration, access, discard, closedEntry, leadingReference});
        // Finish the first GOP that starts past the cutoff: it may contain
        // leading B pictures displayed before its own recovery point.
        if (!discard && access != AvcAccess::None && packet->pts >= upper
                && ++accessPointsPastEnd == 2)
            break;
        if (packets.size() % 256 == 0 && upper > packets.front().pts)
        {
            const double fraction = std::clamp(
                double(packet->pts - packets.front().pts) / (upper - packets.front().pts), 0., 1.);
            status.progress = std::max(status.progress.load(), 0.10 * fraction);
        }
    }
    return packets;
}

void chooseCopies(Cut &cut)
{
    const auto &packets = cut.packets;
    // Only IDRs and immediate, exact recovery points are entry points.
    // The latter can be followed in decode order by leading B pictures.
    std::vector<size_t> groups;
    for (size_t i = 0; i < packets.size(); ++i)
        if (packets[i].access != AvcAccess::None)
            groups.push_back(i);
    groups.push_back(packets.size());

    for (size_t g = 0; g + 1 < groups.size(); ++g)
    {
        const size_t first = groups[g];
        const size_t after = groups[g + 1];
        const auto &key = packets[first];
        if (key.pts < cut.start() || key.pts >= cut.end || key.discard)
        {
            if (!cut.copy.empty())
                break;
            continue;
        }
        const bool enteringRecovery = cut.copy.empty() && key.access == AvcAccess::Recovery;
        if (enteringRecovery && (!key.closedEntry || std::any_of(
                packets.begin() + first, packets.begin() + after,
                [](const FramePacket &p) { return p.leadingReference; })))
            continue;
        bool outside = false;
        Tick firstPicture = INT64_MAX;
        bool needsBoundaryEncode = false;
        const size_t beforeGroup = cut.copy.size();
        for (size_t i = first; i < after; ++i)
        {
            const auto &packet = packets[i];
            if (enteringRecovery && packet.pts < key.pts && !packet.discard)
                continue;
            if (packet.discard || packet.pts < cut.start() || packet.pts >= cut.end)
            {
                outside = true;
                continue;
            }
            firstPicture = std::min(firstPicture, packet.pts);
            if (outside)
                needsBoundaryEncode = true;
            else
                cut.copy.push_back(i);
        }
        if (needsBoundaryEncode)
        {
            // Re-encode from the first picture a decode-order prefix cannot
            // supply. Keep only a prefix that is also contiguous on screen,
            // so an earlier B picture can never follow the encoded tail.
            const auto presentation = std::lower_bound(cut.frames.begin(), cut.frames.end(), firstPicture);
            size_t keep = beforeGroup;
            Tick latest = firstPicture;
            for (size_t i = beforeGroup; i < cut.copy.size(); ++i)
            {
                latest = std::max(latest, packets[cut.copy[i]].pts);
                if (latest == presentation[i - beforeGroup])
                    keep = i + 1;
            }
            cut.copy.resize(keep);
        }
        if (!cut.copy.empty() && outside)
            break;
    }

    cut.head = cut.frames.size();
    cut.tail = cut.frames.size();
    if (cut.copy.empty())
        return;
    std::vector<Tick> copied;
    copied.reserve(cut.copy.size());
    for (size_t i : cut.copy)
        copied.push_back(packets[i].pts);
    std::sort(copied.begin(), copied.end());
    const auto first = std::lower_bound(cut.frames.begin(), cut.frames.end(), copied.front());
    if (size_t(cut.frames.end() - first) < copied.size()
            || !std::equal(copied.begin(), copied.end(), first))
        unsupported(u"The video has a picture order that Original export cannot splice safely."_s);
    cut.head = first - cut.frames.begin();
    cut.tail = cut.head + copied.size();
}

Cut planCut(Input &input, const SmartClip &clip, const AvcConfiguration &avc,
            SmartClipStatus &status)
{
    AVStream *stream = input.video();
    const auto base = stream->time_base;
    const auto bound = [&](double seconds) {
        // Half a microsecond accommodates timestamps printed/entered to six
        // decimal places, without snapping a millisecond mark to an adjacent frame.
        return av_rescale_q(input.origin(), microseconds, base)
             + Tick(std::ceil((seconds - 0.0000005) / av_q2d(base)));
    };
    const Tick lower = bound(clip.start);
    const Tick upper = bound(clip.end);

    Cut cut;
    if (clip.start > 2. && input.seek(stream, bound(clip.start - 2.)))
        cut.seekTo = bound(clip.start - 2.);
    if (cut.seekTo)
        cut.packets = scanVideo(input, avc, upper, status);
    const auto precedesCut = [lower](const FramePacket &p) { return !p.discard && p.pts <= lower; };
    if (!cut.seekTo || std::none_of(cut.packets.begin(), cut.packets.end(), precedesCut))
    {
        // A seek index can be in DTS or have an entry later than requested.
        // Reopen instead of assuming that seek-to-zero rewinds the demuxer.
        cut.seekTo.reset();
        Input fromBeginning(clip.input, status);
        cut.packets = scanVideo(fromBeginning, avc, upper, status);
    }

    Tick next = AV_NOPTS_VALUE;
    Tick latestDuration = 0;
    for (const auto &packet : cut.packets)
    {
        if (packet.discard)
            continue;
        if (packet.pts >= upper && (next == AV_NOPTS_VALUE || packet.pts < next))
            next = packet.pts;
        if (packet.pts < lower || packet.pts >= upper)
            continue;
        cut.frames.push_back(packet.pts);
    }
    std::sort(cut.frames.begin(), cut.frames.end());
    if (cut.frames.empty())
        fail(Problem::NoFrames, u"There are no video frames in the selected range."_s);
    if (std::adjacent_find(cut.frames.begin(), cut.frames.end()) != cut.frames.end())
        unsupported(u"The video has multiple pictures with the same timestamp."_s);
    if (next == AV_NOPTS_VALUE)
    {
        for (const auto &packet : cut.packets)
            if (!packet.discard && packet.pts == cut.frames.back())
                latestDuration = packet.duration;
        if (latestDuration <= 0 && cut.frames.size() > 1)
            latestDuration = cut.frames.back() - cut.frames[cut.frames.size() - 2];
    }
    cut.end = next == AV_NOPTS_VALUE ? cut.frames.back() + std::max<Tick>(1, latestDuration) : next;
    chooseCopies(cut);
    status.progress = 0.12;
    return cut;
}

QStringList ffmpegBase()
{
    return {u"-hide_banner"_s, u"-nostdin"_s, u"-n"_s, u"-v"_s, u"error"_s,
            u"-xerror"_s, u"-progress"_s, u"pipe:1"_s, u"-nostats"_s,
            u"-filter_threads"_s, u"2"_s, u"-filter_complex_threads"_s, u"2"_s};
}

void runFfmpeg(const SmartClip &clip, const QStringList &args, SmartClipStatus &status,
               double progressEnd, double duration, const QString &action)
{
    checkCancelled(status);
    const double progressStart = status.progress;
    QProcess ffmpeg;
    startMediaHelper(ffmpeg, clip.ffmpeg, ffmpegBase() + args);
    if (!ffmpeg.waitForStarted(2000))
        fail(Problem::StartFfmpeg, u"ffmpeg could not be started."_s);
    QByteArray pending;
    QByteArray errors;
    while (true)
    {
        const bool done = ffmpeg.waitForFinished(50);
        if (status.isCancelled() || mediaHelperStopRequested(ffmpeg))
        {
            status.cancelled = true;
            killMediaHelper(&ffmpeg);
            ffmpeg.waitForFinished(1000);
            checkCancelled(status);
        }
        appendFfmpegErrors(errors, ffmpeg.readAllStandardError());
        pending += ffmpeg.readAllStandardOutput();
        const auto lineEnd = pending.lastIndexOf('\n');
        if (lineEnd >= 0 && duration > 0.)
        {
            for (const auto &line : pending.first(lineEnd).split('\n'))
            {
                if (!line.startsWith("out_time_us="))
                    continue;
                bool ok = false;
                const double seconds = line.mid(12).trimmed().toLongLong(&ok) / 1e6;
                if (ok)
                    status.progress = std::max(status.progress.load(), progressStart
                        + (progressEnd - progressStart) * std::clamp(seconds / duration, 0., 1.));
            }
        }
        if (lineEnd >= 0)
            pending.remove(0, lineEnd + 1);
        if (done || ffmpeg.state() == QProcess::NotRunning)
            break;
    }
    if (ffmpeg.exitStatus() != QProcess::NormalExit || ffmpeg.exitCode() != 0)
    {
        fail(errors.contains("No space left on device") ? Problem::Write : Problem::Convert,
             u"%1 (ffmpeg ended with code %2: %3)"_s.arg(action).arg(ffmpeg.exitCode())
                 .arg(ffmpegErrorSummary(errors, clip.input, QFileInfo(clip.part).path())));
    }
    status.progress = progressEnd;
}

struct Edge
{
    QString path;
    Tick start;
    std::vector<Tick> decodeOrder;
    AvcConfiguration avc;
};

QString h264Profile(int profile)
{
    // AVC profile_idc, without FFmpeg's additional constraint bits.
    switch (profile)
    {
        case 66: return u"baseline"_s;
        case 77: return u"main"_s;
        case 100: return u"high"_s;
        case 110: return u"high10"_s;
        case 122: return u"high422"_s;
        case 244: return u"high444"_s;
        default: unsupported(u"This H.264 profile is unsupported in Original export."_s);
    }
}

Edge encodeEdge(const SmartClip &clip, Input &input, const Cut &cut,
                const AvcConfiguration &source, int id,
                size_t first, size_t after, const QString &path,
                SmartClipStatus &status, double progress)
{
    AVStream *stream = input.video();
    const auto base = stream->time_base;
    const Tick start = cut.frames[first];
    const Tick end = after < cut.frames.size() ? cut.frames[after] : cut.end;
    const auto *par = stream->codecpar;
    const QString profile = h264Profile(source.profileIdc());
    const char *pixelFormat = av_get_pix_fmt_name(AVPixelFormat(par->format));
    if (!pixelFormat || par->level <= 0)
        unsupported(u"The source has no known H.264 pixel format or level."_s);
    if (par->field_order != AV_FIELD_PROGRESSIVE && par->field_order != AV_FIELD_UNKNOWN)
        unsupported(u"Interlaced H.264 is unsupported in Original export."_s);

    const QString timeBase = u"%1/%2"_s.arg(base.num).arg(base.den);
    const double seek = std::max(0., start * av_q2d(base) - input.origin() / 1e6 - 2.);
    QStringList args{u"-copyts"_s, u"-ss"_s, ffSeconds(seek), u"-noautorotate"_s,
        u"-threads"_s, u"2"_s, u"-i"_s, clip.input, u"-map"_s, u"0:%1"_s.arg(stream->index),
        u"-map_metadata"_s, u"-1"_s, u"-map_chapters"_s, u"-1"_s, u"-vf"_s,
        u"settb=%1,trim=start_pts=%2:end_pts=%3,setpts=PTS-(%2)"_s.arg(timeBase)
            .arg(start).arg(end),
        u"-frames:v"_s, QString::number(after - first), u"-fps_mode"_s, u"passthrough"_s,
        u"-enc_time_base"_s, timeBase, u"-video_track_timescale"_s, QString::number(base.den),
        u"-c:v"_s, u"libx264"_s, u"-threads:v"_s, u"2"_s, u"-preset"_s, u"veryfast"_s,
        u"-bf"_s, QString::number(par->video_delay > 0 ? 2 : 0),
        u"-pix_fmt"_s, QString::fromLatin1(pixelFormat),
        u"-profile:v"_s, profile, u"-level:v"_s, QString::number(par->level),
        u"-x264-params"_s, u"sps-id=%1:open-gop=0:scenecut=0:b-adapt=0"_s.arg(id)};
    // Lossless AVC uses the High 4:4:4 Predictive profile even with 4:2:0
    // samples. Stay within the input profile for ordinary browser AVC.
    if (profile == u"high444")
        args << u"-qp"_s << u"0"_s;
    else
    {
        // A one-picture edge is all intra and can show more quantization
        // error than a predicted edge at the same CRF. Spend the extra
        // bits on that picture without changing the copied GOPs.
        args << u"-crf"_s << (after - first == 1 ? u"10"_s : u"12"_s);
    }
    const auto color = [&](const QString &option, const char *name) {
        if (name && QByteArrayView(name) != "unknown")
            args << option << QString::fromLatin1(name);
    };
    color(u"-color_range"_s, av_color_range_name(par->color_range));
    color(u"-colorspace"_s, av_color_space_name(par->color_space));
    color(u"-color_primaries"_s, av_color_primaries_name(par->color_primaries));
    color(u"-color_trc"_s, av_color_transfer_name(par->color_trc));
    color(u"-chroma_sample_location"_s, av_chroma_location_name(par->chroma_location));
    args << u"-avoid_negative_ts"_s << u"disabled"_s << path;
    runFfmpeg(clip, args, status, progress, (end - start) * av_q2d(base),
              u"Could not encode a clip boundary."_s);
    Input encoded(path, status, Input::Type::EncodedBoundary);
    const auto *encodedStream = encoded.video();
    const auto *edge = encodedStream->codecpar;
    AvcConfiguration config;
    if (!config.read(bytes(edge->extradata, edge->extradata_size))
            || edge->width != par->width || edge->height != par->height || edge->format != par->format)
        unsupported(u"The encoded boundary does not match the source video format."_s);
    std::vector<Tick> order;
    auto packet = makePacket();
    while (encoded.readVideo(packet.get(), encodedStream->index))
    {
        if (packet->pts == AV_NOPTS_VALUE)
            unsupported(u"The boundary encoder returned a packet without a timestamp."_s);
        const Tick pts = av_rescale_q(packet->pts, encodedStream->time_base, base);
        if (av_compare_ts(packet->pts, encodedStream->time_base, pts, base) != 0)
            unsupported(u"The boundary encoder changed the video time base."_s);
        order.push_back(pts + start);
    }
    auto presentation = order;
    std::sort(presentation.begin(), presentation.end());
    if (!std::equal(presentation.begin(), presentation.end(),
                    cut.frames.begin() + first, cut.frames.begin() + after))
        unsupported(u"The boundary encoder did not preserve the selected frames and timing."_s);
    return {path, start, std::move(order), std::move(config)};
}

struct StreamSelection
{
    QString path;
    QList<int> indices;
    bool intermediate = false;
    bool subtitleSeeked = false;
};

// Stage a single continuous audio encode. Independently seeking and encoding
// audio on either side of a video splice would insert encoder priming twice.
StreamSelection prepareAudio(const SmartClip &clip, Input &input, const Cut &cut,
                             const QDir &stage, SmartClipStatus &status)
{
    QList<AVStream *> source;
    for (unsigned i = 0; i < input.format()->nb_streams; ++i)
        if (auto *s = input.format()->streams[i]; s->codecpar->codec_type == AVMEDIA_TYPE_AUDIO)
            source << s;

    QList<SmartClip::AudioTrack> tracks = clip.tracks;
    if (clip.allAudio)
        for (qsizetype i = 0; i < source.size(); ++i)
            tracks.append({int(i), 1.});
    if (tracks.empty())
    {
        status.progress = 0.58;
        return {};
    }

    const auto base = input.video()->time_base;
    const double length = (cut.end - cut.start()) * av_q2d(base);
    const double seek = std::max(0., cut.start() * av_q2d(base) - input.origin() / 1e6 - 2.);
    const bool mix = clip.mix && tracks.size() > 1;
    const auto start = timestamp(cut.start(), base);
    const auto end = timestamp(cut.end, base);
    const auto originSeconds = ffSeconds(cut.start() * av_q2d(base));
    QStringList filters;
    QStringList maps;
    QStringList metadata;
    QList<int> rates;
    QString mixInputs;
    for (qsizetype i = 0; i < tracks.size(); ++i)
    {
        const auto &track = tracks[i];
        if (track.index < 0 || track.index >= source.size())
            fail(Problem::AudioTrack, u"The clip has an invalid audio track."_s);
        auto *stream = source[track.index];
        // The mixer takes its output layout from the first input.
        if (!mix || i == 0)
            rates << clipAacKbps(stream->codecpar->ch_layout.nb_channels);
        const auto label = u"[a%1]"_s.arg(i);
        filters << u"[0:%1]atrim=start=%2:end=%3,asetpts=PTS-round((%4)/TB),volume=%5%6%7"_s
                   .arg(stream->index).arg(start, end, originSeconds)
                   .arg(track.gain, 0, 'f', 6)
                   .arg(mix ? u",aresample=async=1:first_pts=0"_s : QString(), label);
        if (mix)
            mixInputs += label;
        else
        {
            maps << u"-map"_s << label;
            if (const auto *lang = av_dict_get(stream->metadata, "language", nullptr, 0))
                metadata << u"-metadata:s:a:%1"_s.arg(i)
                         << u"language=%1"_s.arg(QString::fromUtf8(lang->value));
            if (const auto *title = av_dict_get(stream->metadata, "title", nullptr, 0))
                metadata << u"-metadata:s:a:%1"_s.arg(i)
                         << u"title=%1"_s.arg(QString::fromUtf8(title->value));
        }
    }
    if (mix)
    {
        filters << mixInputs + u"amix=inputs=%1:normalize=0:duration=longest,"
                               "alimiter=limit=0.95:latency=1[mixed]"_s.arg(tracks.size());
        maps << u"-map"_s << u"[mixed]"_s;
    }
    const QString path = stage.filePath(clip.mp4 ? u"audio.mp4"_s : u"audio.mka"_s);
    QStringList args{u"-copyts"_s, u"-ss"_s, ffSeconds(seek), u"-threads"_s, u"2"_s,
        u"-i"_s, clip.input, u"-filter_complex"_s, filters.join(u';')};
    args << maps << metadata << u"-t"_s << ffSeconds(length)
         << u"-map_metadata"_s << u"-1"_s << u"-map_chapters"_s << u"-1"_s;
    if (clip.mp4)
        args << clipAacOptions(rates) << u"-use_editlist"_s << u"1"_s;
    else
        args << u"-c:a"_s << u"flac"_s << u"-compression_level"_s << u"3"_s;

    args << u"-avoid_negative_ts"_s << u"disabled"_s << path;
    runFfmpeg(clip, args, status, 0.58, length, u"Could not trim the clip audio."_s);
    QList<int> indices;
    // A muxer can omit tracks that have no audio in the selected interval.
    for (qsizetype i = 0; i < (mix ? 1 : tracks.size()); ++i)
        indices << int(i);
    return {path, indices, true};
}

StreamSelection prepareSubtitles(const SmartClip &clip, Input &input, const Cut &cut,
                                 const QDir &stage, SmartClipStatus &status)
{
    QList<int> indices;
    QStringList maps;
    QStringList codecs;
    bool convert = false;
    const AVOutputFormat *muxer = av_guess_format(clip.mp4 ? "mp4" : "matroska", nullptr, nullptr);
    if (!muxer)
        unsupported(u"This build lacks the selected output container."_s);
    for (unsigned i = 0; i < input.format()->nb_streams; ++i)
    {
        const auto *par = input.format()->streams[i]->codecpar;
        if (par->codec_type != AVMEDIA_TYPE_SUBTITLE)
            continue;
        const auto *description = avcodec_descriptor_get(par->codec_id);
        if (description && (description->props & AV_CODEC_PROP_BITMAP_SUB))
        {
            status.pictureSubtitlesOmitted = true;
            continue;
        }
        if (!description || !(description->props & AV_CODEC_PROP_TEXT_SUB))
            unsupported(u"Original export supports text subtitle tracks."_s);

        const bool compatible = avformat_query_codec(muxer, par->codec_id, FF_COMPLIANCE_NORMAL) > 0;
        const auto codec = compatible ? u"copy"_s : clip.mp4 ? u"mov_text"_s : u"srt"_s;
        maps << u"-map"_s << u"0:%1"_s.arg(i);
        codecs << u"-c:s:%1"_s.arg(indices.size()) << codec;
        indices << int(i);
        convert |= !compatible;
    }
    if (!convert)
    {
        status.progress = 0.65;
        return {clip.input, indices};
    }

    // Retain cues already in progress with a lead-in. Seeking directly
    // to the cut would drop them; reading from the beginning can scan
    // hours of unrelated video.
    const QString path = stage.filePath(clip.mp4 ? u"subtitles.mp4"_s : u"subtitles.mks"_s);
    const auto timeBase = input.video()->time_base;
    const double first = cut.start() * av_q2d(timeBase) - input.origin() / 1e6;
    const double seek = std::max(0., first - clipSubtitleSeekPreroll);
    QStringList args{u"-copyts"_s};
    if (seek > 0.)
        args << u"-ss"_s << ffSeconds(seek);
    args << u"-i"_s << clip.input;
    args << maps << codecs << u"-map_chapters"_s << u"-1"_s
         << u"-to"_s << timestamp(cut.end, timeBase)
         << u"-avoid_negative_ts"_s << u"disabled"_s
         << u"-f"_s << (clip.mp4 ? u"mp4"_s : u"matroska"_s) << path;
    runFfmpeg(clip, args, status, 0.65, cut.end * av_q2d(timeBase),
              u"Could not convert the clip subtitles to the selected container."_s);
    std::iota(indices.begin(), indices.end(), 0);
    return {path, indices, true, seek > 0.};
}

struct FreeOutput
{
    void operator()(AVFormatContext *format) const
    {
        avio_closep(&format->pb);
        avformat_free_context(format);
    }
};

class Muxer
{
public:
    Muxer(const SmartClip &clip, SmartClipStatus &status)
        : m_mp4(clip.mp4), m_status(status)
    {
        AVFormatContext *format = nullptr;
        const QByteArray path = "file:" + avPath(QFileInfo(clip.part).absoluteFilePath());
        const int result = avformat_alloc_output_context2(
            &format, nullptr, m_mp4 ? "mp4" : "matroska", path.constData());
        m_format.reset(format);
        check(result, Problem::Convert, u"Could not create the clip container."_s);
        format->interrupt_callback = {
            [](void *opaque) -> int {
                return static_cast<SmartClipStatus *>(opaque)->isCancelled();
            }, &status
        };
        check(avio_open2(&format->pb, path.constData(), AVIO_FLAG_WRITE, &format->interrupt_callback, nullptr),
              Problem::Write, u"Could not open the clip output."_s);
        // MP4 edit lists represent negative decoding times and AAC priming;
        // Matroska writes video presentation timestamps and FLAC has no priming.
        format->avoid_negative_ts = AVFMT_AVOID_NEG_TS_DISABLED;
    }

    AVStream *addStream(const AVStream *source)
    {
        auto *stream = avformat_new_stream(m_format.get(), nullptr);
        if (!stream)
            check(AVERROR(ENOMEM), Problem::Memory, u"Could not allocate a clip track."_s);
        check(avcodec_parameters_copy(stream->codecpar, source->codecpar),
              Problem::Convert, u"Could not copy the clip track parameters."_s);
        stream->codecpar->codec_tag = 0;
        stream->disposition = source->disposition;
        stream->time_base = source->time_base;
        stream->sample_aspect_ratio = source->sample_aspect_ratio;
        check(av_dict_copy(&stream->metadata, source->metadata, 0),
              Problem::Convert, u"Could not copy the clip track metadata."_s);
#if LIBAVCODEC_VERSION_INT < AV_VERSION_INT(60, 29, 100)
        // Before FFmpeg 7 the rotation matrix was stored on AVStream.
        size_t size = 0;
        const auto *matrix = av_stream_get_side_data(source, AV_PKT_DATA_DISPLAYMATRIX, &size);
        if (matrix && size)
        {
            auto *data = av_stream_new_side_data(stream, AV_PKT_DATA_DISPLAYMATRIX, size);
            if (!data)
                check(AVERROR(ENOMEM), Problem::Memory, u"Could not copy the video orientation."_s);
            std::copy_n(matrix, size, data);
        }
#endif
        return stream;
    }

    void start(AVRational videoBase)
    {
        if (m_mp4)
        {
            auto *options = m_format->priv_data;
            av_opt_set(options, "movflags", "+faststart", 0);
            av_opt_set_int(options, "use_editlist", 1, 0);
            av_opt_set_int(options, "movie_timescale", AV_TIME_BASE, 0);
            av_opt_set_int(options, "video_track_timescale", videoBase.den, 0);
        }
        check(avformat_write_header(m_format.get(), nullptr), Problem::Convert,
              u"Could not write the clip headers."_s);
    }

    void write(AVPacket *packet, AVStream *stream, AVRational sourceBase)
    {
        checkCancelled(m_status);
        av_packet_rescale_ts(packet, sourceBase, stream->time_base);
        packet->stream_index = stream->index;
        packet->pos = -1;
        // Callers merge the sources by DTS. av_interleaved_write_frame
        // would buffer video waiting for potentially very sparse subtitles.
        check(av_write_frame(m_format.get(), packet), Problem::Write, u"Could not write a clip packet."_s);
    }

    void finish()
    {
        checkCancelled(m_status);
        check(av_write_trailer(m_format.get()), Problem::Write, u"Could not finish the clip container."_s);
        check(avio_closep(&m_format->pb), Problem::Write, u"Could not close the clip output."_s);
    }

private:
    bool m_mp4;
    SmartClipStatus &m_status;
    std::unique_ptr<AVFormatContext, FreeOutput> m_format;
};

class ExtraPackets
{
public:
    ExtraPackets(const StreamSelection &selection, Muxer &muxer,
                 const Cut &cut, AVRational base, bool subtitles, SmartClipStatus &status)
        : m_cut(cut), m_videoBase(base), m_subtitles(subtitles),
          m_subtitleSeeked(selection.subtitleSeeked), m_status(status)
    {
        if (selection.indices.empty())
            return;
        m_input = std::make_unique<Input>(selection.path, status, selection.intermediate
                ? Input::Type::AllowEmpty : Input::Type::Normal);
        auto *format = m_input->format();
        if (!format)
        {
            m_input.reset();
            return;
        }
        if (subtitles && !selection.intermediate)
        {
            auto *clock = m_input->video();
            const Tick start = av_rescale_q(cut.start(), base, clock->time_base);
            const Tick origin = av_rescale_q(m_input->origin(), microseconds, clock->time_base);
            const Tick seek = start - av_rescale_q(clipSubtitleSeekPreroll, {1, 1}, clock->time_base);
            if (seek > origin)
            {
                m_subtitleSeeked = m_input->seek(clock, seek);
                if (!m_subtitleSeeked)
                {
                    // The failed seek might have moved the demuxer.
                    checkCancelled(status);
                    m_input = std::make_unique<Input>(selection.path, status);
                    format = m_input->format();
                    clock = m_input->video();
                }
            }
            m_subtitleClock = clock->index;
            // A stream may have no cue near the end, or none at all. Use
            // the video clock with an interleave allowance so that looking
            // for the next subtitle packet does not read the rest of the file.
            m_subtitleReadEnd = av_rescale_q(cut.end, base, clock->time_base)
                + av_rescale_q(clipSubtitleScanTail, {1, 1}, clock->time_base);
        }
        m_outputs.resize(format->nb_streams);
        m_lastSubtitleEnd.resize(format->nb_streams, AV_NOPTS_VALUE);
        for (int i : selection.indices)
        {
            if (i >= int(format->nb_streams))
                continue; // tracks with no samples in the interval can be omitted
            m_outputs[i] = muxer.addStream(format->streams[i]);
        }
        m_packet = makePacket();
        advance();
    }

    void writeThrough(Muxer &muxer, Tick timestamp, AVRational base, ExtraPackets &other)
    {
        // Merge two auxiliary inputs with the video decode clock. Use
        // av_compare_ts so the time bases don't need to be rounded here.
        while (true)
        {
            auto *next = this;
            if (other.m_ready && (!m_ready || other.compare(dts(), m_base) <= 0))
                next = &other;
            if (!next->m_ready || next->compare(timestamp, base) > 0)
                break;
            next->write(muxer);
        }
    }

private:
    Tick dts() const { return m_packet->dts; }

    int compare(Tick timestamp, AVRational base) const
    {
        return av_compare_ts(dts(), m_base, timestamp, base);
    }

    void write(Muxer &muxer)
    {
        muxer.write(m_packet.get(), m_outputs[m_packet->stream_index], m_base);
        advance();
    }

    void advance()
    {
        m_ready = false;
        if (!m_input)
            return;
        auto *packet = m_packet.get();
        while (m_input->read(packet))
        {
            const int index = packet->stream_index;
            if (index == m_subtitleClock)
            {
                const Tick timestamp = packet->dts != AV_NOPTS_VALUE ? packet->dts : packet->pts;
                if (timestamp != AV_NOPTS_VALUE && timestamp > m_subtitleReadEnd)
                {
                    m_input.reset();
                    break;
                }
            }
            auto *output = m_outputs[index];
            if (!output)
                continue;
            m_base = m_input->format()->streams[index]->time_base;
            if (m_subtitles)
            {
                const Tick start = av_rescale_q(m_cut.start(), m_videoBase, m_base);
                const Tick end = av_rescale_q(m_cut.end, m_videoBase, m_base);
                // MOV text includes empty samples to end each preceding cue.
                // The muxer will create new ones for the trimmed cue times.
                const bool movText = output->codecpar->codec_id == AV_CODEC_ID_MOV_TEXT;
                if (movText && packet->size == 2 && packet->data[0] == 0 && packet->data[1] == 0)
                    continue;
                if (packet->pts == AV_NOPTS_VALUE || packet->duration <= 0)
                {
                    m_status.subtitleTimingUnchecked = true;
                    continue;
                }
                const Tick cueEnd = packet->pts + packet->duration;
                if (packet->pts >= end || cueEnd <= start)
                    continue;
                if (m_subtitleSeeked && subtitleCueAtSeekEdge(packet->pts * av_q2d(m_base),
                        cueEnd * av_q2d(m_base), start * av_q2d(m_base)))
                    m_status.subtitleTimingUnchecked = true;
                const Tick last = std::min(end, cueEnd);
                const Tick first = std::max(start, packet->pts);
                packet->pts = packet->dts = first - start;
                packet->duration = last - first;
                if (movText && m_lastSubtitleEnd[index] > packet->pts)
                    fail(Problem::Overlap, u"Overlapping subtitle cues need an MKV output."_s);
                m_lastSubtitleEnd[index] = packet->pts + packet->duration;
            }
            m_ready = true;
            break;
        }
    }

    const Cut &m_cut;
    AVRational m_videoBase;
    bool m_subtitles;
    bool m_subtitleSeeked;
    SmartClipStatus &m_status;
    int m_subtitleClock = -1;
    Tick m_subtitleReadEnd = AV_NOPTS_VALUE;
    std::unique_ptr<Input> m_input;
    std::vector<AVStream *> m_outputs;
    std::vector<Tick> m_lastSubtitleEnd;
    Packet m_packet;
    bool m_ready = false;
    AVRational m_base{1, 1};
};

void setAvcConfiguration(AVCodecParameters *par, const AvcConfiguration &avc)
{
    const QByteArray record = avc.record();
    av_freep(&par->extradata);
    par->extradata = static_cast<uint8_t *>(av_mallocz(record.size() + AV_INPUT_BUFFER_PADDING_SIZE));
    if (!par->extradata)
        check(AVERROR(ENOMEM), Problem::Memory, u"Could not allocate the AVC configuration."_s);
    std::copy(record.begin(), record.end(), par->extradata);
    par->extradata_size = record.size();
}

// Both MP4 (avc1) and Matroska carry the complete configuration out of band.
// Drop redundant parameter-set NALs; retain the slices and other NAL bytes.
void replaceAvcPayload(AVPacket *packet, const QByteArray &sample)
{
    if (sample.size() > INT_MAX)
        unsupported(u"The H.264 sample is too large to write to the clip."_s);
    auto replacement = makePacket();
    check(av_new_packet(replacement.get(), sample.size()), Problem::Memory, u"Could not allocate an AVC sample."_s);
    check(av_packet_copy_props(replacement.get(), packet), Problem::Memory,
          u"Could not copy the AVC sample properties."_s);
    std::copy(sample.begin(), sample.end(), replacement->data);
    av_packet_unref(packet);
    av_packet_move_ref(packet, replacement.get());
}

void normalizeAvc(AVPacket *packet, const AvcConfiguration &config, bool refresh,
                  std::optional<unsigned> &recovery)
{
    const auto payload = bytes(packet->data, packet->size);
    if (av_packet_get_side_data(packet, AV_PKT_DATA_NEW_EXTRADATA, nullptr))
        unsupported(u"The H.264 video changes configuration in the selected range."_s);
    if (refresh)
    {
        const QByteArray sample = avcRefresh(payload, config);
        if (sample.isEmpty())
            unsupported(u"The open GOP cannot be spliced at its recovery point."_s);
        replaceAvcPayload(packet, sample);
        recovery = 0;
        return;
    }
    if (recovery)
    {
        QByteArray sample;
        if (!avcPrunePriorReferences(payload, config, recovery, sample))
            unsupported(u"The open GOP needs unsupported reference-picture management."_s);
        if (!sample.isEmpty())
        {
            replaceAvcPayload(packet, sample);
            return;
        }
    }
    AvcNals nals(payload, config.lengthSize());
    QList<QByteArrayView> retained;
    bool repack = config.lengthSize() != 4;
    for (auto nal = nals.next(); !nal.isEmpty(); nal = nals.next())
    {
        const int type = avcNalType(nal);
        if (type == 7 || type == 8)
        {
            if (!config.hasSet(nal))
                unsupported(u"The H.264 video changes parameter sets in the selected range."_s);
            repack = true;
        }
        else
            retained << nal;
    }
    if (!nals.valid() || retained.empty())
        unsupported(u"The video contains an invalid H.264 access unit."_s);
    if (!repack)
        return;
    QByteArray sample;
    for (const auto &nal : retained)
    {
        char length[4];
        qToBigEndian<quint32>(nal.size(), length);
        sample.append(length, sizeof(length));
        sample.append(nal.data(), nal.size());
    }
    replaceAvcPayload(packet, sample);
}

void muxClip(const SmartClip &clip, Input &input, const Cut &cut, const AvcConfiguration &source,
             const AvcConfiguration &combined, const std::optional<Edge> &head,
             const std::optional<Edge> &tail, const StreamSelection &audio,
             const StreamSelection &subtitles, SmartClipStatus &status)
{
    Muxer muxer(clip, status);
    auto *video = muxer.addStream(input.video());
    setAvcConfiguration(video->codecpar, combined);
    const auto base = video->time_base;
    const Tick frameDuration = cut.end - cut.frames.back();
    if (std::adjacent_find(cut.frames.begin(), cut.frames.end(),
            [frameDuration](Tick a, Tick b) { return b - a != frameDuration; }) == cut.frames.end())
        av_reduce(&video->avg_frame_rate.num, &video->avg_frame_rate.den,
                  base.den, frameDuration * base.num, INT_MAX);
    ExtraPackets audioPackets(audio, muxer, cut, base, false, status);
    ExtraPackets subtitlePackets(subtitles, muxer, cut, base, true, status);
    muxer.start(base);

    // Use the presentation timestamps as increasing slots for the decode
    // clock, with enough lead for every reordered picture across all parts.
    Tick delay = 0;
    size_t index = 0;
    const auto countDelay = [&](Tick pts) {
        delay = std::max(delay, cut.frames[index++] - pts);
    };
    if (head)
        for (Tick pts : head->decodeOrder)
            countDelay(pts);
    for (size_t i : cut.copy)
        countDelay(cut.packets[i].pts);
    if (tail)
        for (Tick pts : tail->decodeOrder)
            countDelay(pts);
    index = 0;
    auto packet = makePacket();
    std::optional<unsigned> recovery;
    const auto write = [&](Tick pts, const AvcConfiguration &avc, bool refresh = false) {
        normalizeAvc(packet.get(), avc, refresh, recovery);
        packet->pts = pts - cut.start();
        packet->dts = cut.frames[index] - cut.start() - delay;
        const Tick next = index + 1 < cut.frames.size() ? cut.frames[index + 1] : cut.end;
        const auto nextPicture = std::upper_bound(cut.frames.begin(), cut.frames.end(), pts);
        // MOV derives all but the last decode duration from DTS differences.
        // It also uses PTS + packet duration to determine the visible end,
        // which can be reached by a sample earlier in decode order.
        packet->duration = index + 1 == cut.frames.size() ? frameDuration
            : (nextPicture == cut.frames.end() ? cut.end : *nextPicture) - pts;
        audioPackets.writeThrough(muxer, packet->dts, base, subtitlePackets);
        muxer.write(packet.get(), video, base);
        ++index;
        status.progress = 0.65 + 0.33 * double(next - cut.start()) / (cut.end - cut.start());
    };
    const auto writeEdge = [&](const Edge &edge) {
        Input encoded(edge.path, status, Input::Type::EncodedBoundary);
        const AVStream *stream = encoded.video();
        for (Tick pts : edge.decodeOrder)
        {
            if (!encoded.readVideo(packet.get(), stream->index)
                    || packet->pts == AV_NOPTS_VALUE
                    || av_compare_ts(packet->pts, stream->time_base, pts - edge.start, base))
                fail(Problem::Convert, u"The boundary packet sequence changed during export."_s);
            write(pts, edge.avc);
        }
        if (encoded.readVideo(packet.get(), stream->index))
            fail(Problem::Convert, u"The boundary encoder returned more frames than requested."_s);
    };

    if (head)
        writeEdge(*head);
    if (!cut.copy.empty())
    {
        Input copyInput(clip.input, status);
        const auto *stream = copyInput.video();
        if (cut.seekTo && !copyInput.seek(copyInput.video(), *cut.seekTo))
            fail(Problem::Read, u"Could not return to the clip start in the source file."_s);
        size_t pos = 0;
        for (size_t wanted : cut.copy)
        {
            do {
                if (!copyInput.readVideo(packet.get(), stream->index)
                        || packet->pts != cut.packets[pos].pts)
                    fail(Problem::Changed, u"The source packet sequence changed during export."_s);
            } while (pos++ < wanted);
            if (cut.packets[wanted].access == AvcAccess::None)
                packet->flags &= ~AV_PKT_FLAG_KEY;
            write(packet->pts, source, wanted == cut.copy.front()
                  && cut.packets[wanted].access == AvcAccess::Recovery);
        }
    }
    if (tail)
        writeEdge(*tail);
    audioPackets.writeThrough(muxer, INT64_MAX, base, subtitlePackets);
    muxer.finish();
}

} // namespace

QString exportSmartClip(const SmartClip &clip, SmartClipStatus &status)
{
    try
    {
        const QDir stage = QFileInfo(clip.part).dir();
        Input input(clip.input, status);
        const auto *video = input.video()->codecpar;
        if (video->codec_id != AV_CODEC_ID_H264)
            unsupported(u"Original export currently supports H.264 video."_s);

        AvcConfiguration source;
        if (!source.read(bytes(video->extradata, video->extradata_size)))
            unsupported(u"The video has no supported AVC decoder configuration."_s);

        const Cut cut = planCut(input, clip, source, status);
        if (clip.mp4 && (clip.subtitleCheckedThroughUs || !clip.subtitleOverlaps.isEmpty()))
        {
            // The last picture is kept until the next presentation time,
            // which can extend beyond the requested end.
            const auto base = input.video()->time_base;
            const Tick first = av_rescale_q(cut.start(), base, microseconds) - input.origin();
            const Tick after = av_rescale_q(cut.end, base, microseconds) - input.origin();
            if (clip.subtitleCheckedThroughUs && after > *clip.subtitleCheckedThroughUs)
                status.subtitleTimingUnchecked = true;
            if (std::any_of(clip.subtitleOverlaps.cbegin(), clip.subtitleOverlaps.cend(),
                            [&](const SubtitleOverlap &span) { return span.intersects(first, after); }))
            {
                status.requiresMatroska = true;
                fail(Problem::Overlap, u"Overlapping subtitle cues need an MKV output."_s);
            }
        }
        auto combined = source;
        std::optional<Edge> head;
        std::optional<Edge> tail;
        const auto encode = [&](size_t first, size_t after, const QString &name, double progress) {
            const int id = cut.copy.empty() ? 0 : combined.availableId();
            if (id < 0)
                unsupported(u"The source uses every available AVC parameter-set ID."_s);
            auto edge = encodeEdge(clip, input, cut, source, id, first, after,
                                   stage.filePath(name), status, progress);
            if (cut.copy.empty())
                combined = edge.avc;
            else if (!combined.merge(edge.avc))
                unsupported(u"The boundary encoder produced incompatible AVC parameters."_s);
            return edge;
        };
        if (cut.head)
            head = encode(0, cut.head, u"head.mp4"_s, 0.30);
        if (cut.tail < cut.frames.size())
            tail = encode(cut.tail, cut.frames.size(), u"tail.mp4"_s, 0.45);
        status.progress = 0.45;
        const auto audio = prepareAudio(clip, input, cut, stage, status);
        const auto subtitles = prepareSubtitles(clip, input, cut, stage, status);
        muxClip(clip, input, cut, source, combined, head, tail, audio, subtitles, status);
        return {};
    }
    catch (const Failure &error)
    {
        status.unsupported = error.problem == Problem::Unsupported;
        const auto problem = status.cancelled ? Problem::Cancelled : error.problem;
        // An unsupported video is exported in another way
        if (problem == Problem::Unsupported)
            qInfo("Clip export: %s", qUtf8Printable(error.detail));
        else if (problem != Problem::Cancelled)
            qWarning("Clip export: %s", qUtf8Printable(error.detail));
        return failureText(problem);
    }
    catch (const std::bad_alloc &)
    {
        return failureText(Problem::Memory);
    }
}

} // namespace terrikon

#else // No libavformat in this build.

QString terrikon::exportSmartClip(const SmartClip &, SmartClipStatus &status)
{
    status.unsupported = true;
    return QStringLiteral("Original export is unavailable in this build. Choose Re-encode to export this clip.");
}

#endif
