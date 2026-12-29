/*****************************************************************************
 * media_tools.hpp: clip export, waveforms and thumbnails through ffmpeg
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
#ifndef TERRIKON_MEDIA_TOOLS_HPP
#define TERRIKON_MEDIA_TOOLS_HPP

#include <QElapsedTimer>
#include <QDeadlineTimer>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariant>
#include <QVector>

#include <atomic>
#include <memory>
#include <optional>
#include "smart_clip.hpp"

class QFileDialog;
class QTemporaryDir;

#include <QCoreApplication>
#include <QPointer>
#include "worker_reply.hpp"
#include "media_task_limit.hpp"
#include "latest_media_task_queue.hpp"
#include <QHash>
#include <thread>

namespace terrikon {

struct ClipProbeCache;

/* Path of the ffmpeg tool "name" ("ffmpeg", "ffprobe"): next to the
 * executable, in its "tools" folder, or in PATH. Empty if not found. */
QString findTool(const QString &name);

/* Cache folder for "kind" data of a media file, keyed by its path, size and
 * modification time so an edited file gets fresh data. Created on demand. */
enum class PreviewCacheClearResult { Complete, Deferred, Incomplete, Failed };
PreviewCacheClearResult clearPreviewCache();

/* Keeps this plugin in memory until the process ends. For code that leaves
 * a thread behind: VLC unloads its plugins on the way out, and a thread
 * still waiting for a drive would come back to code that is gone. */
void keepPluginLoaded();

/* Whether a file and its folder can be written. Asked on a thread of its
 * own and waited for only briefly: a network drive that does not answer
 * keeps the asker as long as Windows tries (about 20 s). While there is no
 * answer, this says no. */
bool writableSoon(const QString &file, const QString &folder);

QString mediaTasksBusyText();
void showMediaTasksBusy();

// No queued backlog behind a stopped drive. A declined job receives its
// own GUI callback, never a fabricated successful result.
// Workers must not capture QObject or libVLC owner pointers.
template<class Work, class Done, class Busy>
void offThread(QObject *context, Work work, Done done, MediaTaskLane lane, Busy onBusy)
{
    const auto ticket = mediaTaskTicket();
    if (!*ticket)
        return;
    auto *receiver = new WorkerReply(context);
    auto inbox = receiver->inbox();
    if (!launchMediaTask(lane, [inbox, ticket, work = std::move(work), done]() mutable {
            if (*ticket && inbox->isOpen())
            {
                auto result = work();
                if (*ticket)
                    inbox->post(std::move(result), [ticket, done](const auto &value) {
                        if (*ticket)
                            done(value);
                    });
            }
        }))
        inbox->post(false, [ticket, onBusy = std::move(onBusy)](bool) {
            if (*ticket)
                onBusy();
        });
}

template<class Work, class Done>
void offThread(QObject *context, Work work, Done done, MediaTaskLane lane = MediaTaskLane::Background)
{
    offThread(context, std::move(work), done, lane, [] {});
}

// Automatic requests wait for real capacity, coalesced by context/scope.
template<class Work, class Done, class Current>
void offThreadLatest(QObject *context, MediaTaskScope scope, Work work, Done done,
                     MediaTaskLane lane, Current current, std::function<void()> unavailable = {},
                     std::function<void()> admitted = {})
{
    LatestMediaTaskQueue::submit(context, scope, lane, current,
        [context, work = std::move(work), done, current, lane, admitted](const LatestMediaTaskQueue::Token &token) mutable {
            auto *receiver = new WorkerReply(context);
            auto inbox = receiver->inbox();
            const auto started = tryLaunchMediaTask(lane, [inbox, work, done, current, token]() mutable {
                if (*token && inbox->isOpen())
                {
                    auto result = work();
                    if (*token)
                        inbox->post(std::move(result), [done, current, token](const auto &result) {
                            if (*token && current())
                                done(result);
                        });
                    else if (inbox->isOpen())
                        inbox->post(false, [](bool) {});
                }
                else if (inbox->isOpen())
                    inbox->post(false, [](bool) {});
            });
            if (started != MediaTaskStart::Started)
                delete receiver;
            else if (admitted)
                admitted();
            return started;
        }, std::move(unavailable));
}

/* Cuts a clip out of a local file, optionally re-mixing its audio tracks,
 * fitting it to a file size or cropping it to 9:16. */
class ClipExporter : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY runningChanged FINAL)
    Q_PROPERTY(bool saveAsPending READ saveAsPending NOTIFY saveAsPendingChanged FINAL)
    // Set when the last clip could not be cut exactly: what was done instead
    Q_PROPERTY(QString note READ note NOTIFY runningChanged FINAL)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged FINAL)
    /* Seconds into the clip the encoder has reached in the current pass */
    /* Size of the clip measure() was last asked about, in bytes; 0 while
     * unknown */
    Q_PROPERTY(double measuredBytes READ measuredBytes NOTIFY measuredChanged FINAL)
    Q_PROPERTY(bool measuring READ measuring NOTIFY measuredChanged FINAL)
    /* Seconds the clip being made still needs at the pace so far; -1 while
     * unknown */
    Q_PROPERTY(double secondsLeft READ secondsLeft NOTIFY secondsLeftChanged FINAL)
    /* Size of the last clip made when it came out over its size limit, else 0 */
    Q_PROPERTY(double overLimitBytes READ overLimitBytes NOTIFY finished FINAL)
    Q_PROPERTY(bool copied READ copied NOTIFY finished FINAL)
    /* Changes when the size of a source file becomes known: read it in
     * bindings that call estimateBytes() so they are worked out again */
    Q_PROPERTY(int sourceRevision READ sourceRevision NOTIFY sourceChanged FINAL)
    Q_PROPERTY(int encoderRevision READ encoderRevision NOTIFY encodersChanged FINAL)

public:
    explicit ClipExporter(QObject *parent = nullptr, bool lazy = false);
    Q_INVOKABLE void prepare();
    ~ClipExporter() override;

    /* params:
     *   input (local path), start and end (seconds)
     *   tracks: [{ index (audio stream number), volume (0..2), enabled }],
     *           all audio tracks at their original gain if empty
     *   merge: mix the enabled tracks into one
     *   preset: "copy" (frame-accurate Original), "keyframe" (legacy stream
     *           copy), "quality" or "size"
     *   targetBytes: file size limit for "size"
     *   vertical, cropX, cropY (0..1), cropZoom (1..4): 9:16 crop; the
     *           position of the crop window and how much it is zoomed in
     *   output: destination path, next to the input if empty
     *   temporary: write to a temporary folder (for copying only)
     *   copyToClipboard: put the resulting file on the clipboard */
    Q_INVOKABLE bool start(const QVariantMap &params);
    Q_INVOKABLE void cancel();
    Q_INVOKABLE QVariantMap jobOrigin() const;
    /* Rough size of the clip "params" would give, in bytes; 0 if unknown.
     * mediaLength (seconds) is the length of the whole input. */
    Q_INVOKABLE double estimateBytes(const QVariantMap &params) const;
    /* Finds out the size of the clip "params" would give, in the
     * background, into measuredBytes. Copy-based export: estimated from
     * the sizes of source packets. Re-encoding: a few short
     * pieces of the clip are encoded with the same settings and the
     * result is scaled to the whole length. */
    Q_INVOKABLE void measure(const QVariantMap &params);
    /* Suggests a destination on a worker, then opens a chooser. Only an
     * accepted path is reported, with the original snapshot of params. */
    Q_INVOKABLE bool requestSaveAs(const QVariantMap &params);
    Q_INVOKABLE void cancelSaveAs();
    /* Shows a file in the system file manager, selected where possible */
    Q_INVOKABLE void reveal(const QString &path) const;
    /* Whether the ffmpeg found can encode "h264", "hevc" or "av1" */
    Q_INVOKABLE bool canEncode(const QString &codec) const;

    bool running() const { return m_process != nullptr || m_starting || m_smart != nullptr; }
    bool saveAsPending() const { return m_saveAsCancelled != nullptr; }
    int sourceRevision() const { return m_sourceRevision; }
    double progress() const { return m_progress; }
    double measuredBytes() const { return m_measuredBytes; }
    bool measuring() const { return m_meter != nullptr || m_measureWaiting || m_samplePlanning; }
    int encoderRevision() const { return m_encoderRevision; }
    double secondsLeft() const { return m_secondsLeft; }
    QString note() const { return m_note; }
    double overLimitBytes() const { return double(m_overLimitBytes); }
    bool copied() const { return m_copyToClipboard; }

    struct Plan
    {
        QList<QStringList> passes; /* ffmpeg arguments of each pass */
        QString input;
        QString output;
        bool automaticContainer = false;
        QString part;   /* what ffmpeg writes, published when done */
        std::shared_ptr<QTemporaryDir> clipboardDirectory;
        std::shared_ptr<QTemporaryDir> staging;
        std::optional<SmartClip> smart;
        QString note;   /* what was done instead of the exact cut */
        QString error;
    };
    enum class PlanUse { Export, Suggestion, QualitySample, SizeSample };
    /* "cancelled" stops reading the subtitles of a plan no longer wanted */
    static Plan plan(const QVariantMap &params, const QString &passLogPrefix,
                     std::shared_ptr<std::atomic_bool> cancelled = {}, bool requireMatroska = false,
                     PlanUse use = PlanUse::Export,
                     std::shared_ptr<ClipProbeCache> cache = {});
    QString publish();

signals:
    void runningChanged();
    void saveAsPendingChanged();
    void saveAsAccepted(const QVariantMap &params);
    void saveAsFailed(const QString &error, const QVariantMap &origin);
    void progressChanged();
    void measuredChanged();
    void secondsLeftChanged();
    void finished(bool ok, const QString &output, const QString &error, const QVariantMap &origin);
    void sourceChanged();
    void encodersChanged();

private:
    /* Size of a source file, 0 if it does not exist, -1 while it is being
     * looked up away from the interface thread (sourceChanged follows) */
    qint64 sourceSize(const QString &path) const;
    void planInBackground(const QVariantMap &params, std::function<void(Plan)> apply);
    void started(Plan plan);
    void runSmartClip();
    void startFallback();
    void runPass();
    void onOutput();
    void onFinished(int exitCode, QProcess::ExitStatus status);
    void completeExport(qint64 size);
    void finish(bool ok, QString error);
    void setProgress(double progress);
    void updateProgress(double progress);
    void refreshEncoders(bool retry = true);
    void pruneOldClipboardClips();
    void stopMeasuring();
    void resetSaveAs();
    void measureNextSample();

    QPointer<QFileDialog> m_saveAsDialog;
    std::shared_ptr<std::atomic_bool> m_saveAsCancelled;
    QProcess *m_process = nullptr;
    std::shared_ptr<SmartClipStatus> m_smart;
    QTimer m_smartPoll;
    bool m_starting = false;      /* the plan is being made */
    quint64 m_starts = 0;
    std::shared_ptr<std::atomic_bool> m_planCancelled; /* of the plan being made */
    struct SourceSizeEntry
    {
        qint64 size;
        QDeadlineTimer retryAfter;
    };
    mutable QHash<QString, SourceSizeEntry> m_sourceSizes;
    mutable QString m_sourceLookup;
    mutable quint64 m_sourceLookupId = 0;
    mutable bool m_sourcePending = false;
    int m_sourceRevision = 0;
    bool m_measureWaiting = false; /* measure() waits for the source size */
    Plan m_plan;
    QString m_note;
    int m_pass = 0;
    double m_length = 0.;
    double m_progress = 0.;
    bool m_copyToClipboard = false;
    QByteArray m_errors;
    QByteArray m_progressLine;
    QElapsedTimer m_elapsed;
    double m_secondsLeft = -1.;
    double m_targetBytes = 0.;
    qint64 m_overLimitBytes = 0;
    std::unique_ptr<QTemporaryDir> m_tmp;

    QProcess *m_meter = nullptr;
    std::shared_ptr<ClipProbeCache> m_probeCache;
    std::shared_ptr<std::atomic_bool> m_encoderCancelled;
    QStringList m_encoders;
    int m_encoderRevision = 0;
    quint64 m_encoderRequest = 0;
    bool m_prepared = false;
    bool m_encoderPending = false;
    quint64 m_measureRequest = 0;
    bool m_samplePlanning = false;
    double m_measuredBytes = 0.;
    double m_bestBytes = 0.; /* full quality, measured, for the size limit */
    QVariantMap m_params;     /* of the clip being made */
    bool m_requireMatroska = false;
    bool m_retried = false;
    bool m_cancelled = false; /* cancel() asked, whatever ffmpeg did */
    QVariantMap m_measureParams;
    QList<QPair<double, double>> m_samples; /* start, length still to encode */
    double m_sampledSeconds = 0.;
    double m_sampledBytes = 0.;
    std::shared_ptr<QTemporaryDir> m_meterTmp;
    QList<int> m_measuredAudio;
    bool m_measureAllAudio = false;
    bool m_measureAac = false;
    bool m_measureMix = false;
};

/* Peak levels of every audio track of a file, for drawing one waveform
 * per track. Tracks are decoded one after the other in the background. */
class WaveformLoader : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int trackCount READ trackCount NOTIFY tracksChanged FINAL)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged FINAL)

public:
    /* One peak per 50 ms */
    static constexpr int peaksPerSecond = 20;

    explicit WaveformLoader(QObject *parent = nullptr);
    ~WaveformLoader() override;

    Q_INVOKABLE void load(const QString &path, bool allowSlow = false);
    /* Same for a media URL; anything but a local file clears */
    Q_INVOKABLE void loadUrl(const QUrl &url, bool allowSlow = false) { load(url.isLocalFile() ? url.toLocalFile() : QString(), allowSlow); }
    Q_INVOKABLE void clear();
    /* "count" peaks (0..1) covering the whole track, empty if not loaded */
    Q_INVOKABLE QVariantList peaks(int track, int count) const;
    Q_INVOKABLE bool isLoaded(int track) const;

    int trackCount() const { return m_tracks.size(); }
    bool loading() const { return m_loading; }

signals:
    void tracksChanged();
    void loadingChanged();
    void trackLoaded(int track);

private:
    void probe();
    void decodeNext();
    void onDecodeOutput();
    void onDecodeFinished(int exitCode, QProcess::ExitStatus status);
    void stop();

    QString m_path;
    QString m_cacheDir;
    std::shared_ptr<void> m_cacheLifetime;
    quint64 m_loads = 0;
    QVector<QVector<float>> m_tracks;
    QVector<bool> m_loaded;
    QVector<bool> m_attempted;
    bool m_loading = false;
    int m_current = -1;
    QProcess *m_process = nullptr;
    QByteArray m_pending;
    float m_peak = 0.f;
    quint64 m_samplesInPeak = 0;
    quint64 m_samplesPerPeak = 0;
};

/* Thumbnails of a file, tiled into JPEG sheets, so the seek bar preview
 * can show a frame instantly while hovering. A quick pass over key frames
 * comes first; a second one, decoding everything, then gives a frame
 * every second and replaces it. Both are cached. */
class ThumbnailStrip : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged FINAL)
    Q_PROPERTY(int count READ count NOTIFY readyChanged FINAL)
    /* Only the quick set from key frames, never the dense one (a preview
     * on hovering a video in the library) */
    Q_PROPERTY(bool keyFramesOnly MEMBER m_keyFramesOnly FINAL)
    /* The media's length (seconds) when already known: a rough set of a
     * few frames, each sought to, then comes first, in a moment even for a
     * long file */
    Q_PROPERTY(double duration MEMBER m_duration FINAL)
    /* Whether the dense pass, which decodes every frame, may run now: the
     * seek bar allows it only while the video is paused. Turned off, a
     * running dense pass stops; it starts again a moment after it is
     * allowed, once the stopped one has exited. */
    Q_PROPERTY(bool denseAllowed READ denseAllowed WRITE setDenseAllowed FINAL)

public:
    static constexpr int cellWidth = 160;
    static constexpr int cellHeight = 90;
    static constexpr int columns = 8;
    static constexpr int rows = 8;
    /* Spacing of the quick key frame pass and of the dense pass */
    static constexpr double keySpacing = 2.;
    static constexpr double denseSpacing = 1.;

    explicit ThumbnailStrip(QObject *parent = nullptr);
    ~ThumbnailStrip() override;

    Q_INVOKABLE void load(const QString &path);
    /* Same for a media URL; anything but a local file clears */
    Q_INVOKABLE void loadUrl(const QUrl &url) { load(url.isLocalFile() ? url.toLocalFile() : QString()); }
    Q_INVOKABLE void clear();
    /* { source (file URL of the sheet), x, y, width, height, time } of the
     * thumbnail closest before "seconds", empty map if none */
    Q_INVOKABLE QVariantMap frameAt(double seconds) const;
    /* The frame number "index" (wrapping around), same map as frameAt() */
    Q_INVOKABLE QVariantMap frameNumber(int index) const;

    bool ready() const { return m_ready; }
    int count() const { return m_times.size(); }
    bool denseAllowed() const { return m_denseAllowed; }
    void setDenseAllowed(bool allowed);

signals:
    void readyChanged();

private:
    void loadFrom(const QString &dir);
    bool readIndex(const QString &dir, int cellsPerSheet = columns * rows);
    void startPass(bool dense);
    void startDensePass();
    void tryDensePass();
    void startQuickPass();
    void startQuickBatch(const QString &ffmpeg, int batch);
    void onFinished(int exitCode, QProcess::ExitStatus status);
    void readProcessLog();
    bool beginStage(const QString &cacheDir);
    void stop();

    QString m_path;
    QString m_cacheDir;
    std::shared_ptr<void> m_cacheLifetime;
    quint64 m_loads = 0;
    bool m_keyFramesOnly = false;
    bool m_slow = false;   /* a big file on a network drive */
    QString m_sheetDir; /* where the sheets in use are */
    int m_cellsPerSheet = columns * rows;
    bool m_densePass = false;
    bool m_denseAllowed = true;
    bool m_denseWaiting = false; /* wanted, not started yet */
    bool m_denseSoftware = false; /* the GPU decoding failed once */
    QPointer<QProcess> m_denseExiting; /* a stopped dense pass not gone yet */
    QTimer m_denseDelay;          /* a pause has to last a moment */
    int m_quickBatch = -1;
    double m_duration = 0.;
    std::shared_ptr<QTemporaryDir> m_stage;
    QVector<double> m_quickTimes;
    QVector<double> m_decodedTimes;
    QByteArray m_logLine;
    bool m_badIndex = false;
    QVector<double> m_times;
    bool m_ready = false;
    QProcess *m_process = nullptr;
};

}

#endif
