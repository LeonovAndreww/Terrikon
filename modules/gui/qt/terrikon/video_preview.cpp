/*****************************************************************************
 * video_preview.cpp: a small muted player inside a library tile
 *****************************************************************************
 * Copyright (C) 2026 Terrikon contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/
#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "video_preview.hpp"
#include "media_tools.hpp"
#include "qt.hpp"

#include <vlc_common.h>
#include <vlc_cxx_helpers.hpp>
#include <vlc_player.h>
#include <vlc_input_item.h>
#include <vlc_variables.h>

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QQuickWindow>
#include <QPointer>
#include <QSGSimpleTextureNode>
#include <QSettings>
#include <QSet>

#include <algorithm>
#include <atomic>
#ifdef _WIN32
# include <windows.h>
#endif
#include <cstring>
#include <mutex>
#include <future>
#include <vector>
#include <utility>

namespace terrikon {

qt_intf_t *VideoPreview::s_intf = nullptr;

/* UI-thread ownership. The background stops use the VLC interface's
 * children; not one of them may outlive ThreadCleanup. */
static QSet<VideoPreview *> s_items;
static std::vector<std::future<void>> s_stopping;
static unsigned s_players = 0;
static qt_intf_t *s_stoppingInterface = nullptr;
static std::atomic_bool s_hoverEnabled{true};
static std::mutex s_resumeLock;
static QHash<QString, double> s_resume;
static constexpr qsizetype maxResumeEntries = 256;

static void reapPreviews()
{
    const auto done = [](std::future<void> &job) {
        return job.wait_for(std::chrono::seconds::zero()) == std::future_status::ready;
    };
    s_stopping.erase(std::remove_if(s_stopping.begin(), s_stopping.end(), done), s_stopping.end());
}


/* What the video output thread and the item share; it outlives both */
struct PreviewFrames
{
    std::mutex lock;
    QImage writing;     /* the output decodes into it */
    QImage shown;       /* a copy of the last complete frame */
    bool fresh = false;
    VideoPreview *item = nullptr; /* cleared when the item goes */
    quint64 generation = 0;
};

static const unsigned maxWidth = 640;

static unsigned setupFormat(void **opaque, char *chroma, unsigned *width, unsigned *height,
                            unsigned *pitches, unsigned *lines)
{
    auto frames = static_cast<PreviewFrames *>(*opaque);
    /* scaled down to what a tile shows, the shape kept */
    unsigned w = std::min(*width, maxWidth);
    unsigned h = *width ? (unsigned)((uint64_t)*height * w / *width) : *height;
    w &= ~1u;
    h &= ~1u;
    if (w == 0 || h == 0)
        return 0;
    /* B, G, R, A in memory: what QImage::Format_RGB32 holds */
    memcpy(chroma, "BGRA", 4);
    *width = w;
    *height = h;
    pitches[0] = w * 4;
    lines[0] = h;
    std::lock_guard<std::mutex> lock(frames->lock);
    frames->writing = QImage(int(w), int(h), QImage::Format_RGB32);
    frames->writing.fill(Qt::black);
    return 1;
}

static void *lockFrame(void *opaque, void **planes)
{
    auto frames = static_cast<PreviewFrames *>(opaque);
    planes[0] = frames->writing.bits();
    return nullptr;
}

static void displayFrame(void *opaque, void *)
{
    auto frames = static_cast<PreviewFrames *>(opaque);
    std::lock_guard<std::mutex> lock(frames->lock);
    frames->shown = frames->writing.copy();
    frames->fresh = true;
    if (frames->item)
        QMetaObject::invokeMethod(frames->item, "frameReady", Qt::QueuedConnection,
                                  Q_ARG(quint64, frames->generation));
}

void VideoPreview::setInterface(qt_intf_t *intf)
{
    s_intf = intf;
}

void VideoPreview::setHoverEnabled(bool enabled)
{
    if (s_hoverEnabled.exchange(enabled) == enabled || enabled)
        return;
    {
        std::lock_guard<std::mutex> lock(s_resumeLock);
        s_resume.clear();
    }
    const auto items = s_items;
    for (VideoPreview *item : items)
        if (s_items.contains(item) && !item->m_backdrop)
            item->stop();
}

void VideoPreview::beginShutdown(qt_intf_t *intf)
{
    if (s_intf != intf || !intf)
        return;
    s_intf = nullptr;
    s_stoppingInterface = intf;
    const auto items = s_items;
    for (VideoPreview *item : items)
        if (s_items.contains(item))
            item->stop();
}

void VideoPreview::shutdown(qt_intf_t *intf)
{
    beginShutdown(intf);
    if (s_stoppingInterface != intf || !intf)
        return;
    // Retiring players still own libVLC objects. Do not let a slow input
    // outlive their interface or discard their frame callback storage.
    for (auto &job : s_stopping)
        job.wait();
    s_stopping.clear();
    s_stoppingInterface = nullptr;
}

double VideoPreview::resumeTime(const QString &mrl, bool take)
{
    std::lock_guard<std::mutex> lock(s_resumeLock);
    if (!s_hoverEnabled)
        return 0.;
    const double t = s_resume.value(mrl, 0.);
    if (take)
        s_resume.remove(mrl);
    return t;
}

static QString keyOf(const QUrl &url)
{
    return QUrl::fromPercentEncoding(url.toString(QUrl::FullyEncoded).toUtf8());
}

VideoPreview::VideoPreview(QQuickItem *parent)
    : QQuickItem(parent)
{
    s_items.insert(this);
    setFlag(ItemHasContents, true);
    m_poll.setInterval(250);
    connect(&m_poll, &QTimer::timeout, this, &VideoPreview::poll);
    m_retry.setInterval(250);
    m_retry.setSingleShot(true);
    connect(&m_retry, &QTimer::timeout, this, [this] {
        if (!m_player && !m_source.isEmpty())
            start();
    });
}

VideoPreview::~VideoPreview()
{
    s_items.remove(this);
    stop();
}

static QSettings previewSettings()
{
    return QSettings(QSettings::IniFormat, QSettings::UserScope,
                     QStringLiteral("terrikon"), QStringLiteral("library"));
}

bool VideoPreview::muted() const
{
    return previewSettings().value(QStringLiteral("Preview/muted"), true).toBool();
}

void VideoPreview::setMuted(bool muted)
{
    if (muted == this->muted())
        return;
    previewSettings().setValue(QStringLiteral("Preview/muted"), muted);
    if (m_player)
    {
        vlc_player_Lock(m_player);
        vlc_player_aout_Mute(m_player, muted);
        vlc_player_Unlock(m_player);
    }
    emit mutedChanged();
}

void VideoPreview::setVolume(double volume)
{
    if (qFuzzyCompare(volume, m_volume))
        return;
    m_volume = volume;
    if (m_player)
    {
        vlc_player_Lock(m_player);
        vlc_player_aout_SetVolume(m_player, float(m_volume));
        vlc_player_Unlock(m_player);
    }
    emit volumeChanged();
}

void VideoPreview::setSource(const QUrl &source)
{
    if (source == m_source)
        return;
    const QPointer<VideoPreview> self(this);
    const auto stoppedGeneration = m_generation + 1;
    stop();
    if (!self || m_generation != stoppedGeneration)
        return; // A notification during stop changed the source again.
    m_source = source;
    m_startTime = 0.;
    m_position = m_time = m_length = 0.;
    m_problemAsked = false;
    const bool hadProblem = !m_problem.isEmpty();
    m_problem.clear();

    if (!m_source.isEmpty())
        start();
    const auto generation = m_generation;
    emit sourceChanged();
    if (self && m_generation == generation)
        emit progressChanged();
    if (self && m_generation == generation && hadProblem)
        emit problemChanged();
}

void VideoPreview::start()
{
    if (m_player || !s_intf || (!m_backdrop && !s_hoverEnabled))
        return;
    reapPreviews();
    if (s_players + s_stopping.size() >= 8)
    {
        /* Don't stack up an input and a thread per hovered tile on slow
         * media. Retry only if this item still needs the same preview. */
        m_retry.start();
        return;
    }
    /* The player's settings go on an object of its own, its parent, as
     * libvlc does for its players: the output into memory, no subtitles,
     * decoding on the processor (frames come back to memory anyway). Its
     * parent not being the libvlc instance, it is a secondary player: it
     * writes nothing to the media library. */
    vlc_object_t *owner = static_cast<vlc_object_t *>(vlc_object_create(VLC_OBJECT(s_intf), sizeof(vlc_object_t)));
    if (!owner)
        return;
    /* A preview asks nothing and reports nothing: a file gone or unreadable
     * leaves the tile without a preview, not an error on the screen (the
     * player and its input inherit this). */
    owner->no_interact = true;
    m_frames = std::make_shared<PreviewFrames>();
    m_frames->item = this;
    m_frames->generation = ++m_generation;
    var_Create(owner, "vout", VLC_VAR_STRING);
    var_SetString(owner, "vout", "vmem");
    var_Create(owner, "vmem-setup", VLC_VAR_ADDRESS);
    var_SetAddress(owner, "vmem-setup", (void *)setupFormat);
    var_Create(owner, "vmem-lock", VLC_VAR_ADDRESS);
    var_SetAddress(owner, "vmem-lock", (void *)lockFrame);
    var_Create(owner, "vmem-display", VLC_VAR_ADDRESS);
    var_SetAddress(owner, "vmem-display", (void *)displayFrame);
    var_Create(owner, "vmem-data", VLC_VAR_ADDRESS);
    var_SetAddress(owner, "vmem-data", m_frames.get());
    /* No window: VLC makes one for any video output, even one drawing into
     * memory, and the preview's took the player's own (the video then
     * opened in a window of its own) or flashed white windows */
    var_Create(owner, "window", VLC_VAR_STRING);
    var_SetString(owner, "window", "wdummy");
    /* subtitles shown, as video sites show them in their previews */
    var_Create(owner, "spu", VLC_VAR_BOOL);
    var_SetBool(owner, "spu", true);
    var_Create(owner, "dec-dev", VLC_VAR_STRING);
    var_SetString(owner, "dec-dev", "none");
    /* the main player's video filters and visualizations are not for it */
    var_Create(owner, "video-filter", VLC_VAR_STRING);
    var_Create(owner, "audio-visual", VLC_VAR_STRING);
    /* Its sound in a Windows audio session of its own: muting it, which
     * the output does on the session, must not mute the main player (and
     * Windows keeps a session's volume from run to run). Its volume is not
     * saved over the main player's either. */
    var_Create(owner, "volume-save", VLC_VAR_BOOL);
    var_SetBool(owner, "volume-save", false);

    vlc_player_t *player = vlc_player_New(owner, VLC_PLAYER_LOCK_NORMAL);
    if (!player)
    {
        vlc_object_delete(owner);
        m_frames.reset();
        return;
    }
    m_owner = owner;

    const QByteArray mrl = m_source.toString(QUrl::FullyEncoded).toUtf8();
    input_item_t *item = input_item_New(mrl.constData(), nullptr);
    if (!item)
    {
        vlc_player_Delete(player);
        vlc_object_delete(owner);
        m_owner = nullptr;
        m_frames.reset();
        return;
    }
    /* back where the last preview of it was left */
    if (m_startTime <= 0. && !m_backdrop)
        m_startTime = resumeTime(keyOf(m_source));
    if (m_startTime > 0.)
    {
        const QByteArray option = QStringLiteral(":start-time=%1").arg(m_startTime, 0, 'f', 2).toUtf8();
        input_item_AddOption(item, option.constData(), VLC_INPUT_OPTION_TRUSTED);
    }
    /* no window, no fullscreen: only this item shows it */
    input_item_AddOption(item, ":no-video-title-show", VLC_INPUT_OPTION_TRUSTED);
    if (m_backdrop)
    {
        /* the picture alone: the player in front has the rest */
        input_item_AddOption(item, ":no-audio", VLC_INPUT_OPTION_TRUSTED);
        input_item_AddOption(item, ":no-spu", VLC_INPUT_OPTION_TRUSTED);
    }
    else
    {
        /* the first subtitles, if any */
        input_item_AddOption(item, ":sub-track=0", VLC_INPUT_OPTION_TRUSTED);
        /* over and over, as long as it is pointed at */
        input_item_AddOption(item, ":input-repeat=65535", VLC_INPUT_OPTION_TRUSTED);
    }

    vlc_player_Lock(player);
    vlc_player_aout_Mute(player, muted());
    vlc_player_aout_SetVolume(player, float(m_volume));
    vlc_player_SetCurrentMedia(player, item);
    vlc_player_Start(player);
    if (m_paused)
        vlc_player_Pause(player);
    vlc_player_Unlock(player);
    input_item_Release(item);

    m_player = player;
    ++s_players;
    m_started.start();
    m_poll.start();
}

void VideoPreview::stop()
{
    ++m_generation;
    m_retry.stop();
    m_poll.stop();
    if (m_player && !m_backdrop && s_hoverEnabled && m_hasFrame)
    {
        // Take the position without running poll(), which can start I/O
        // to diagnose a failed preview just as it is being torn down.
        vlc_tick_t time, length;
        {
            vlc_locker<vlc_player_t, vlc_player_Lock, vlc_player_Unlock> lock{m_player};
            time = vlc_player_GetTime(m_player);
            length = vlc_player_GetLength(m_player);
        }
        std::lock_guard<std::mutex> lock(s_resumeLock);
        const QString key = keyOf(m_source);
        if (time > VLC_TICK_FROM_SEC(1) &&
            (length <= 0 || time < length - VLC_TICK_FROM_SEC(2)))
        {
            if (s_resume.size() >= maxResumeEntries && !s_resume.contains(key))
                s_resume.erase(s_resume.begin());
            s_resume.insert(key, secf_from_vlc_tick(time));
        }
        else
            s_resume.remove(key);
    }
    if (m_frames)
    {
        std::lock_guard<std::mutex> lock(m_frames->lock);
        m_frames->item = nullptr;
    }
    if (m_player)
    {
        /* Stopping waits for the input to end (a slow drive...): not on the
         * interface thread. The frames stay alive until the output is gone. */
        vlc_player_t *player = m_player;
        vlc_object_t *owner = m_owner;
        std::shared_ptr<PreviewFrames> frames = m_frames;
        m_player = nullptr;
        m_owner = nullptr;
        --s_players;
        reapPreviews();
        const auto release = [player, owner, frames] {
            vlc_player_Lock(player);
            vlc_player_Stop(player);
            vlc_player_Unlock(player);
            vlc_player_Delete(player);
            vlc_object_delete(owner);
            (void)frames;
        };
        try
        {
            s_stopping.push_back(std::async(std::launch::async, release));
        }
        catch (const std::system_error &)
        {
            /* If thread creation fails, still release before the parent. */
            release();
        }
    }
    m_frames.reset();
    const bool hadFrame = std::exchange(m_hasFrame, false);
    update();
    if (hadFrame)
        emit hasFrameChanged();
}

void VideoPreview::seek(double position)
{
    if (!m_player)
        return;
    vlc_player_Lock(m_player);
    vlc_player_SetPosition(m_player, std::clamp(position, 0., 1.));
    if (!vlc_player_IsStarted(m_player))
        vlc_player_Start(m_player);
    vlc_player_Unlock(m_player);
    poll();
}

void VideoPreview::seekTime(double seconds)
{
    if (!m_player)
        return;
    vlc_player_Lock(m_player);
    vlc_player_SeekByTime(m_player, vlc_tick_from_sec(std::max(0., seconds)),
                          VLC_PLAYER_SEEK_PRECISE, VLC_PLAYER_WHENCE_ABSOLUTE);
    vlc_player_Unlock(m_player);
    poll();
}

void VideoPreview::setPaused(bool paused)
{
    if (paused == m_paused)
        return;
    m_paused = paused;
    if (m_player)
    {
        vlc_player_Lock(m_player);
        if (paused)
            vlc_player_Pause(m_player);
        else
            vlc_player_Resume(m_player);
        vlc_player_Unlock(m_player);
    }
    emit pausedChanged();
}

/* Small and blurred by boxes: the picture behind the round video */
static QImage softened(const QImage &frame)
{
    const int w = 64;
    const int h = std::max(1, int(qint64(w) * frame.height() / std::max(1, frame.width())));
    QImage img = frame.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                      .convertToFormat(QImage::Format_RGB32);
    QImage tmp(img.size(), QImage::Format_RGB32);
    const int r = 2;
    for (int pass = 0; pass < 3; ++pass)
        for (int dir = 0; dir < 2; ++dir)
        {
            const QImage &src = dir == 0 ? img : tmp;
            QImage &dst = dir == 0 ? tmp : img;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                {
                    int sr = 0, sg = 0, sb = 0, n = 0;
                    for (int k = -r; k <= r; ++k)
                    {
                        const int xx = dir == 0 ? std::clamp(x + k, 0, w - 1) : x;
                        const int yy = dir == 1 ? std::clamp(y + k, 0, h - 1) : y;
                        const QRgb p = reinterpret_cast<const QRgb *>(src.constScanLine(yy))[xx];
                        sr += qRed(p); sg += qGreen(p); sb += qBlue(p); ++n;
                    }
                    reinterpret_cast<QRgb *>(dst.scanLine(y))[x] = qRgb(sr / n, sg / n, sb / n);
                }
        }
    return img;
}

QString VideoPreview::diagnose(const QUrl &source, bool failed)
{
    const QString fallback = failed ? qtr("This video can't be played") : QString();
    if (!source.isLocalFile())
        return failed ? qtr("This stream can't be opened") : QString();
    const QString path = QDir::toNativeSeparators(source.toLocalFile());
#ifdef _WIN32
    const std::wstring wpath = path.toStdWString();
    if (GetFileAttributesW(wpath.c_str()) != INVALID_FILE_ATTRIBUTES)
        return fallback; /* there, but not playable */
    const DWORD error = GetLastError();

    /* where it lives: a drive letter, or a share */
    QString drive;
    UINT type = DRIVE_UNKNOWN;
    if (path.size() > 2 && path[1] == QLatin1Char(':'))
    {
        drive = path.left(2).toUpper();
        type = GetDriveTypeW(QString(drive + QLatin1Char('\\')).toStdWString().c_str());
        if (type == DRIVE_NO_ROOT_DIR)
            return qtr("Drive %1 is not connected").arg(drive);
    }
    const bool network = path.startsWith(QLatin1String("\\\\")) || type == DRIVE_REMOTE;
    switch (error)
    {
        case ERROR_BAD_NETPATH:
        case ERROR_BAD_NET_NAME:
        case ERROR_NETWORK_UNREACHABLE:
        case ERROR_HOST_UNREACHABLE:
        case ERROR_SEM_TIMEOUT:
        case ERROR_UNEXP_NET_ERR:
        case ERROR_NETNAME_DELETED:
        case ERROR_CONNECTION_UNAVAIL:
            return qtr("The network folder does not answer");
        case ERROR_ACCESS_DENIED:
            return qtr("No access to the file");
        case ERROR_NOT_READY:
            return qtr("Drive %1 is not ready").arg(drive);
        case ERROR_FILE_NOT_FOUND:
            return qtr("The file was deleted or moved");
        case ERROR_PATH_NOT_FOUND:
            if (type == DRIVE_REMOVABLE)
                return qtr("Not on the drive in %1: another one is plugged in?").arg(drive);
            return network ? qtr("The network folder does not answer")
                           : qtr("Its folder was deleted or moved");
        default:
            return fallback;
    }
#else
    if (QFileInfo::exists(path))
        return fallback;
    return QFileInfo::exists(QFileInfo(path).absolutePath())
           ? qtr("The file was deleted or moved") : qtr("Its folder was deleted or moved");
#endif
}

void VideoPreview::poll()
{
    if (!m_player)
        return;
    vlc_player_Lock(m_player);
    const double position = vlc_player_GetPosition(m_player);
    const vlc_tick_t time = vlc_player_GetTime(m_player);
    const vlc_tick_t length = vlc_player_GetLength(m_player);
    const bool failed = vlc_player_GetError(m_player) != VLC_PLAYER_ERROR_NONE;
    vlc_player_Unlock(m_player);
    /* no picture yet, a while after the start, or the player failed: the
     * player may stop without telling of an error */
    if (!m_hasFrame && !m_problemAsked && (failed || m_started.elapsed() > 1500))
    {
        /* the drive may not answer for a while: asked aside */
        m_problemAsked = true;
        const QUrl source = m_source;
        const auto generation = m_generation;
        offThreadLatest(this, MediaTaskScope::PreviewDiagnosis, [source, failed] { return diagnose(source, failed); },
                  [this](const QString &problem) {
            m_problem = problem;
            emit problemChanged();
        }, MediaTaskLane::Background, [this, generation] {
            return generation == m_generation && m_player && !m_hasFrame;
        });
    }
    m_position = position >= 0. ? position : 0.;
    m_time = time != VLC_TICK_INVALID ? secf_from_vlc_tick(time) : 0.;
    if (length != VLC_TICK_INVALID && length > 0)
        m_length = secf_from_vlc_tick(length); /* kept between repeats */
    emit progressChanged();
}

void VideoPreview::frameReady(quint64 generation)
{
    if (generation != m_generation || !m_player || !m_frames)
        return;
    const bool hadFrame = std::exchange(m_hasFrame, true);
    update();
    if (!hadFrame)
        emit hasFrameChanged();
}

QSGNode *VideoPreview::updatePaintNode(QSGNode *old, UpdatePaintNodeData *)
{
    auto node = static_cast<QSGSimpleTextureNode *>(old);
    QImage image;
    if (m_frames)
    {
        std::lock_guard<std::mutex> lock(m_frames->lock);
        if (m_frames->fresh)
        {
            image = m_frames->shown;
            m_frames->fresh = false;
        }
    }
    if (!m_hasFrame)
    {
        delete node;
        return nullptr;
    }
    if (!node)
    {
        node = new QSGSimpleTextureNode;
        node->setOwnsTexture(true);
        node->setFiltering(QSGTexture::Linear);
    }
    if (!image.isNull() && m_soft)
        image = softened(image);
    if (!image.isNull())
        node->setTexture(window()->createTextureFromImage(image));
    if (!node->texture())
    {
        delete node;
        return nullptr;
    }
    /* filling the tile, the overflow cut off, as the cover */
    const QSizeF tex = node->texture()->textureSize();
    const QRectF target = boundingRect();
    QRectF source(QPointF(0, 0), tex);
    if (tex.width() > 0 && tex.height() > 0 && target.height() > 0)
    {
        const double ratio = target.width() / target.height();
        if (tex.width() / tex.height() > ratio)
        {
            const double w = tex.height() * ratio;
            source = QRectF((tex.width() - w) / 2, 0, w, tex.height());
        }
        else
        {
            const double h = tex.width() / ratio;
            source = QRectF(0, (tex.height() - h) / 2, tex.width(), h);
        }
    }
    node->setRect(target);
    node->setSourceRect(source);
    return node;
}

}
