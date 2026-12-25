/*****************************************************************************
 * smart_clip.hpp: frame-accurate export with copied video between the cuts
 *****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *****************************************************************************/

#ifndef TERRIKON_SMART_CLIP_HPP
#define TERRIKON_SMART_CLIP_HPP

#include <QList>
#include <QString>
#include <atomic>
#include <memory>
#include <optional>

namespace terrikon {

// Subtitle cues can begin before the clip. Check a real lead-in without
// reading potentially hours of interleaved video and audio from the start.
inline constexpr int clipSubtitleSeekPreroll = 90;
inline constexpr int clipSubtitleScanTail = 5;

// An unusually long cue still showing at the cut and beginning near the
// seek boundary is evidence that the window might miss other active cues.
inline bool subtitleCueAtSeekEdge(double cueStart, double cueEnd, double clipStart)
{
    return cueStart <= clipStart - clipSubtitleSeekPreroll + clipSubtitleScanTail
        && cueEnd > clipStart;
}

struct SubtitleOverlap
{
    qint64 startUs;
    qint64 endUs;

    bool intersects(qint64 firstUs, qint64 afterUs) const
    {
        return startUs < afterUs && endUs > firstUs;
    }
};

struct SmartClip
{
    struct AudioTrack { int index; double gain; };

    QString input;
    QString part;
    QString ffmpeg;
    double start;
    double end;
    bool mp4;
    bool allAudio;
    bool mix;
    QList<AudioTrack> tracks;
    QList<SubtitleOverlap> subtitleOverlaps;
    std::optional<qint64> subtitleCheckedThroughUs;
};

struct SmartClipStatus
{
    std::atomic_bool cancelled{false};
    // Set before launching the worker; unchanged throughout its lifetime.
    std::shared_ptr<const std::atomic_bool> session;
    bool isCancelled() const { return cancelled || (session && !*session); }
    std::atomic<double> progress{0.};
    // Set with the error when the video is one the exact cut does not
    // handle (another codec, an H.264 variant it cannot splice)
    std::atomic_bool unsupported{false};
    // Read by the caller after the worker finishes.
    bool pictureSubtitlesOmitted = false;
    bool requiresMatroska = false;
    bool subtitleTimingUnchecked = false;
};

// Runs on a worker. The caller owns the private output directory and publishes
// part only on success. An empty result means success.
QString exportSmartClip(const SmartClip &clip, SmartClipStatus &status);

}

#endif
