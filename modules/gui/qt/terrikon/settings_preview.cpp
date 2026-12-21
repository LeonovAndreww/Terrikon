// SPDX-License-Identifier: GPL-2.0-or-later

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "settings_preview.hpp"

#include <vlc_common.h>
#include <vlc_filter.h>
#include <vlc_picture.h>

#include <QByteArray>
#include <QRunnable>
#include <QThread>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace terrikon
{
namespace
{
using Error = SettingsPreviewResult::Error;
using Chain = std::unique_ptr<filter_chain_t, decltype(&filter_chain_Delete)>;
using Picture = std::unique_ptr<picture_t, decltype(&picture_Release)>;

constexpr unsigned width = 384;
constexpr unsigned height = 216;

struct Format
{
    es_format_t es;
    Format()
    {
        es_format_Init(&es, VIDEO_ES, VLC_CODEC_I420);
        video_format_Setup(&es.video, VLC_CODEC_I420, width, height, width, height, 1, 1);
        es.video.space = COLOR_SPACE_BT601;
        es.video.color_range = COLOR_RANGE_LIMITED;
    }
    ~Format() { es_format_Clean(&es); }
};

struct Yuv { uint8_t y, u, v; };

Yuv samplePixel(unsigned x, unsigned y)
{
    // A synthetic landscape with an asymmetric landmark, a luma ramp and
    // six colour patches. No user file, decoder, clock or media output.
    constexpr std::array<Yuv, 6> patches {{
        {81, 90, 240}, {145, 54, 34}, {41, 240, 110},
        {210, 16, 146}, {170, 166, 16}, {106, 202, 222}
    }};
    if (y >= 180)
        return {uint8_t(16 + x * 219 / (width - 1)), 128, 128};
    if (y >= 154)
        return patches[x / (width / patches.size())];

    const int dx = int(x) - 283, dy = int(y) - 51;
    if (dx * dx + dy * dy < 26 * 26)
        return {222, 71, 166};
    if (int(y) > 149 - std::max(0, 89 - std::abs(int(x) - 112)))
        return {uint8_t(61 + y / 4), 110, 94};
    if (int(y) > 154 - std::max(0, 61 - std::abs(int(x) - 283) / 2))
        return {uint8_t(48 + y / 3), 153, 106};
    return {uint8_t(127 + y / 2), uint8_t(175 - x / 12), 111};
}

Picture sampleFrame(const video_format_t &format)
{
    Picture image(picture_NewFromFormat(&format), picture_Release);
    if (!image)
        return image;
    for (unsigned y = 0; y < height; ++y)
    {
        auto *luma = image->p[0].p_pixels + y * image->p[0].i_pitch;
        for (unsigned x = 0; x < width; ++x)
            luma[x] = samplePixel(x, y).y;
    }
    for (unsigned y = 0; y < height / 2; ++y)
    {
        auto *cb = image->p[1].p_pixels + y * image->p[1].i_pitch;
        auto *cr = image->p[2].p_pixels + y * image->p[2].i_pitch;
        for (unsigned x = 0; x < width / 2; ++x)
        {
            const auto c = samplePixel(2 * x + 1, 2 * y + 1);
            cb[x] = c.u;
            cr[x] = c.v;
        }
    }
    return image;
}

QByteArray number(double value, double minimum, double maximum, double fallback)
{
    return QByteArray::number(std::isfinite(value) ? std::clamp(value, minimum, maximum) : fallback,
                              'g', 9);
}

QByteArray filterSpec(const VideoFilterPreview &value)
{
    using Effect = VideoFilterPreview::Effect;
    switch (value.effect)
    {
        case Effect::Off: return {};
        case Effect::Invert: return QByteArrayLiteral("invert");
        case Effect::Sepia:
            return QByteArrayLiteral("sepia{intensity=")
                 + QByteArray::number(std::clamp(value.sepiaIntensity, 0, 255)) + '}';
        case Effect::Adjust:
            return QByteArrayLiteral("adjust{brightness=") + number(value.brightness, 0, 2, 1)
                 + ",contrast=" + number(value.contrast, 0, 2, 1)
                 + ",hue=" + number(value.hue, -180, 180, 0)
                 + ",saturation=" + number(value.saturation, 0, 3, 1)
                 + ",gamma=" + number(value.gamma, 0.01, 10, 1) + '}';
    }
    return {};
}

// Display our known, limited-range BT.601 sample without importing a
// converter module or depending on platform-specific packed pixel formats.
// VLC still supplies all the actual filter math, in the I420 sample space.
QImage sampleToImage(const picture_t &picture, const std::atomic_bool &cancel)
{
    if (picture.format.i_chroma != VLC_CODEC_I420 || picture.i_planes != 3 ||
        picture.format.i_visible_width != width || picture.format.i_visible_height != height ||
        picture.format.i_x_offset || picture.format.i_y_offset)
        return {};
    for (int i = 0; i < 3; ++i)
    {
        const unsigned divisor = i ? 2 : 1;
        if (picture.p[i].i_pitch < int(width / divisor) ||
            picture.p[i].i_lines < int(height / divisor))
            return {};
    }

    QImage result(int(width), int(height), QImage::Format_RGB32);
    if (result.isNull())
        return result;
    const auto channel = [](int value) { return std::clamp(value + 128, 0, 255 * 256) / 256; };
    for (unsigned y = 0; y < height; ++y)
    {
        if ((y % 16) == 0 && cancel.load())
            return {};
        auto *row = reinterpret_cast<QRgb *>(result.scanLine(int(y)));
        const auto *luma = picture.p[0].p_pixels + y * picture.p[0].i_pitch;
        const auto *cb = picture.p[1].p_pixels + (y / 2) * picture.p[1].i_pitch;
        const auto *cr = picture.p[2].p_pixels + (y / 2) * picture.p[2].i_pitch;
        for (unsigned x = 0; x < width; ++x)
        {
            const int yy = 298 * (int(luma[x]) - 16);
            const int u = int(cb[x / 2]) - 128;
            const int v = int(cr[x / 2]) - 128;
            row[x] = qRgb(channel(yy + 409 * v), channel(yy - 100 * u - 208 * v),
                          channel(yy + 516 * u));
        }
    }
    return result;
}

QImage renderVideo(vlc_object_t *parent, const VideoFilterPreview &settings,
                   const std::atomic_bool &cancel, Error &error)
{
    const Format input;
    auto picture = sampleFrame(input.es.video);
    if (cancel.load())
        return {};
    if (!picture)
    {
        error = Error::RenderFailed;
        return {};
    }

    const auto spec = filterSpec(settings);
    if (!spec.isEmpty())
    {
        Chain chain(filter_chain_NewVideo(parent, false, nullptr), filter_chain_Delete);
        if (!chain)
        {
            error = Error::RenderFailed;
            return {};
        }
        filter_chain_Reset(chain.get(), &input.es, nullptr, &input.es);
        if (filter_chain_AppendFromString(chain.get(), spec.constData()) != 1)
        {
            error = Error::MissingFilter;
            return {};
        }
        if (cancel.load())
            return {};
        picture.reset(filter_chain_VideoFilter(chain.get(), picture.release()));
    }

    auto image = picture ? sampleToImage(*picture, cancel) : QImage{};
    if (image.isNull() && !cancel.load())
        error = Error::RenderFailed;
    return image;
}

}

SettingsPreviewModel::SettingsPreviewModel(vlc_object_t *parentObject, bool enabled, QObject *parent)
    : QObject(parent), m_vlcParent(parentObject), m_enabled(enabled)
{
    m_pool.setMaxThreadCount(1);
    m_pool.setExpiryTimeout(3000);
}

SettingsPreviewModel::~SettingsPreviewModel()
{
    invalidate();
    // A running VLC filter is synchronous. Join before the borrowed VLC
    // object can go away; queued functors targeting this QObject are dropped.
    m_pool.waitForDone();
}

void SettingsPreviewModel::setEnabled(bool enabled)
{
    Q_ASSERT(QThread::currentThread() == thread());
    if (m_enabled == enabled)
        return;
    m_enabled = enabled;
    if (!enabled)
        invalidate();
    emit changed();
}

void SettingsPreviewModel::request(const VideoFilterPreview &before, const VideoFilterPreview &after)
{
    enqueue([parent = m_vlcParent, before, after](const std::atomic_bool &cancel) {
        SettingsPreviewResult result;
        if (!parent)
        {
            result.error = Error::NoVlc;
            return result;
        }
        result.before = renderVideo(parent, before, cancel, result.error);
        if (result.before.isNull() || cancel.load())
            return result;
        result.after = renderVideo(parent, after, cancel, result.error);
        if (!result.after.isNull())
            result.fidelity = SettingsPreviewResult::Fidelity::VlcCpuFilter;
        return result;
    });
}

void SettingsPreviewModel::cancel()
{
    Q_ASSERT(QThread::currentThread() == thread());
    invalidate();
    emit changed();
}

void SettingsPreviewModel::invalidate()
{
    ++m_revision;
    if (m_cancel)
        m_cancel->store(true);
    m_pending = {};
    m_wanted = false;
    m_result = {};
}

void SettingsPreviewModel::enqueue(Job job)
{
    Q_ASSERT(QThread::currentThread() == thread());
    if (!m_enabled)
        return;
    invalidate();
    m_pending = std::move(job);
    m_wanted = true;
    startPending();
    emit changed();
}

void SettingsPreviewModel::startPending()
{
    if (m_cancel || !m_pending)
        return;
    const auto revision = m_revision;
    const auto cancel = m_cancel = std::make_shared<std::atomic_bool>(false);
    auto job = std::exchange(m_pending, {});
    m_pool.start(QRunnable::create([this, revision, cancel, job = std::move(job)] {
        auto result = job(*cancel);
        QMetaObject::invokeMethod(this, [this, revision, result = std::move(result)]() mutable {
            m_cancel.reset();
            if (m_enabled && revision == m_revision)
            {
                m_result = std::move(result);
                m_wanted = false;
            }
            startPending();
            emit changed();
        }, Qt::QueuedConnection);
    }));
}

}
