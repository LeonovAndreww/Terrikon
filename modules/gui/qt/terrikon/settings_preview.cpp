// SPDX-License-Identifier: GPL-2.0-or-later

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "settings_preview.hpp"
#include "audio_bars_geometry.hpp"

#include <vlc_common.h>
#include <vlc_filter.h>
#include <vlc_picture.h>

#include "../../../audio_filter/terrikon_tap.h"

#include <QByteArray>
#include <QFontMetricsF>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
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

template<class Draft, class Paint>
SettingsPreviewResult illustrate(const Draft &before, const Draft &after,
                                 const std::atomic_bool &cancel, Paint paint)
{
    SettingsPreviewResult result;
    const Format input;
    const auto picture = sampleFrame(input.es.video);
    const auto sample = picture ? sampleToImage(*picture, cancel) : QImage{};
    if (cancel.load())
        return result;
    if (sample.isNull())
    {
        result.error = Error::RenderFailed;
        return result;
    }
    result.before = paint(sample, before);
    if (cancel.load())
        return result;
    result.after = paint(sample, after);
    if (result.before.isNull() || result.after.isNull())
        result.error = Error::RenderFailed;
    else
        result.fidelity = SettingsPreviewResult::Fidelity::Illustrative;
    return result;
}

QString elideSample(const QString &text, const QFont &font, qreal available)
{
    // The preview is a single cue/title, not a subtitle document.
    const auto line = text.left(160).section(QLatin1Char('\n'), 0, 0);
    return QFontMetricsF(font).elidedText(line, Qt::ElideRight, available);
}

QImage paintSubtitle(QImage image, const SubtitleSettingsPreview &value)
{
    if (!value.enabled || value.text.isEmpty())
        return image;

    QFont font = value.font;
    font.setPixelSize(std::clamp(20 * std::clamp(value.textScale, 10, 500) / 100, 8, 65));
    const auto text = elideSample(value.text, font, image.width() - 28);
    QPainterPath glyphs;
    glyphs.addText(QPointF(0, 0), font, text);
    if (glyphs.isEmpty())
        return image;
    const auto bounds = glyphs.boundingRect();
    const auto margin = std::clamp(value.bottomMargin, -24, image.height() / 2);
    glyphs.translate(image.width() / 2.0 - bounds.center().x(),
                     image.height() - 12 - margin - bounds.bottom());

    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto box = glyphs.boundingRect().adjusted(-6, -4, 6, 4);
    if (value.background.alpha() > 0)
        painter.fillRect(box, value.background);
    if (value.shadow.alpha() > 0)
        painter.fillPath(glyphs.translated(2, 2), value.shadow);
    if (value.outlineThickness > 0 && value.outline.alpha() > 0)
    {
        const auto thickness = std::clamp(value.outlineThickness, 0, 50) * font.pixelSize() / 100.0;
        painter.strokePath(glyphs, QPen(value.outline, 2 * thickness, Qt::SolidLine,
                                      Qt::RoundCap, Qt::RoundJoin));
    }
    painter.fillPath(glyphs, value.foreground);
    painter.end();
    return image;
}

QImage paintOsd(QImage image, const OsdSettingsPreview &value)
{
    if (!value.enabled || !value.showTitle || value.titleTimeoutMs <= 0 || value.title.isEmpty())
        return image;

    QFont font;
    font.setPixelSize(14);
    const auto text = elideSample(value.title, font, image.width() - 40);
    const QFontMetricsF metrics(font);
    const QSizeF size(metrics.horizontalAdvance(text) + 16, metrics.height() + 8);
    const auto align = value.alignment;
    const qreal x = align.testFlag(Qt::AlignLeft) ? 10 :
                    align.testFlag(Qt::AlignRight) ? image.width() - size.width() - 10 :
                    (image.width() - size.width()) / 2;
    const qreal y = align.testFlag(Qt::AlignTop) ? 10 :
                    align.testFlag(Qt::AlignBottom) ? image.height() - size.height() - 10 :
                    (image.height() - size.height()) / 2;

    QPainter painter(&image);
    painter.setRenderHint(QPainter::TextAntialiasing);
    const QRectF badge({x, y}, size);
    painter.fillRect(badge, QColor(0, 0, 0, 176));
    painter.setPen(Qt::white);
    painter.setFont(font);
    painter.drawText(badge, Qt::AlignCenter, text);
    painter.end();
    return image;
}

QImage paintInterface(const QImage &sample, const InterfaceSettingsPreview &value)
{
    const qreal scale = std::isfinite(value.scale) ? std::clamp(value.scale, 0.3, 3.0) : 1;
    const auto &palette = value.palette;
    const int pad = std::max(3, qRound(8 * scale));
    const int bar = std::max(12, qRound(24 * scale));
    const int h = sample.height(), w = sample.width();
    QImage image(sample.size(), QImage::Format_RGB32);
    if (image.isNull())
        return image;

    image.fill(palette.color(QPalette::Window).rgb());
    QPainter painter(&image);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const QRect preview(pad, bar + pad, w - 2 * pad, h - 2 * bar - 2 * pad);
    painter.fillRect(preview, palette.color(QPalette::Base));
    const QSize fit = sample.size().scaled(preview.size(), Qt::KeepAspectRatio);
    const QRect video(preview.center() - QPoint(fit.width() / 2, fit.height() / 2), fit);
    painter.drawImage(video, sample);

    QFont font;
    font.setPixelSize(std::max(7, qRound(14 * scale)));
    painter.setFont(font);
    painter.setPen(palette.color(QPalette::WindowText));
    painter.drawText(QRect(pad, 0, w - 2 * pad, bar), Qt::AlignVCenter | Qt::AlignLeft,
                     elideSample(value.label.isEmpty() ? QStringLiteral("Aa") : value.label,
                                 font, w - 2 * pad));

    const int buttonWidth = std::clamp(qRound(50 * scale), 22, (w - 4 * pad) / 2);
    const int buttonHeight = std::max(8, (bar * 2) / 3);
    const int buttonTop = h - bar + (bar - buttonHeight) / 2;
    const QRect selected(pad, buttonTop, buttonWidth, buttonHeight);
    painter.fillRect(selected, palette.color(QPalette::Highlight));
    painter.setPen(palette.color(QPalette::HighlightedText));
    painter.drawText(selected, Qt::AlignCenter, QStringLiteral("Aa"));
    const QRect button(pad * 2 + buttonWidth, buttonTop, buttonWidth, buttonHeight);
    painter.fillRect(button, palette.color(QPalette::Button));
    painter.setPen(palette.color(QPalette::ButtonText));
    painter.drawText(button, Qt::AlignCenter, QStringLiteral("Aa"));
    painter.end();
    return image;
}

QImage paintBars(QImage image, const AudioBarsSettingsPreview &value)
{
    if (!value.enabled)
        return image;

    constexpr std::array<unsigned, 16> envelope {{
        61, 82, 73, 51, 43, 68, 80, 44, 29, 57, 35, 25, 42, 30, 22, 12
    }};
    constexpr int bands = TERRIKON_TAP_BANDS;
    const AudioBarsGeometry geometry(image.width(), image.height(), bands, value.fill);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto withOpacity = [](QColor color, float opacity) {
        color.setAlphaF(color.alphaF() * opacity);
        return color;
    };
    const qreal hw = geometry.halfWidth();
    for (int band = 0; band < bands; ++band)
    {
        const float level = float(envelope[size_t(band) * envelope.size() / bands]) / 100.f;
        const qreal x = geometry.x(band);
        const qreal bottom = geometry.base();
        const qreal tip = geometry.tip(level);
        QLinearGradient fill(x, bottom, x, tip);
        fill.setColorAt(0, withOpacity(value.low, .4f));
        fill.setColorAt(1, withOpacity(value.high, .75f));
        painter.fillRect(QRectF(x - hw, tip, 2 * hw, bottom - tip), fill);
        if (value.showPeaks)
        {
            const auto peak = geometry.peak(std::min(1.f, level + .12f));
            painter.fillRect(QRectF(x - hw * .8, peak - 1.5, 2 * hw * .8, 1.5),
                             withOpacity(value.high, .8f));
        }
    }
    painter.end();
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

quint64 SettingsPreviewModel::request(const VideoFilterPreview &before, const VideoFilterPreview &after)
{
    return enqueue([parent = m_vlcParent, before, after](const std::atomic_bool &cancel) {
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

Qt::Alignment OsdSettingsPreview::alignmentFromVlc(int position)
{
    Qt::Alignment align = (position & SUBPICTURE_ALIGN_LEFT) ? Qt::AlignLeft :
                          (position & SUBPICTURE_ALIGN_RIGHT) ? Qt::AlignRight : Qt::AlignHCenter;
    align |= (position & SUBPICTURE_ALIGN_TOP) ? Qt::AlignTop :
             (position & SUBPICTURE_ALIGN_BOTTOM) ? Qt::AlignBottom : Qt::AlignVCenter;
    return align;
}

quint64 SettingsPreviewModel::request(const SubtitleSettingsPreview &before, const SubtitleSettingsPreview &after)
{
    return enqueue([before, after](const std::atomic_bool &cancel) {
        return illustrate(before, after, cancel, paintSubtitle);
    });
}

quint64 SettingsPreviewModel::request(const OsdSettingsPreview &before, const OsdSettingsPreview &after)
{
    return enqueue([before, after](const std::atomic_bool &cancel) {
        return illustrate(before, after, cancel, paintOsd);
    });
}

quint64 SettingsPreviewModel::request(const InterfaceSettingsPreview &before, const InterfaceSettingsPreview &after)
{
    return enqueue([before, after](const std::atomic_bool &cancel) {
        return illustrate(before, after, cancel, paintInterface);
    });
}

quint64 SettingsPreviewModel::request(const AudioBarsSettingsPreview &before, const AudioBarsSettingsPreview &after)
{
    return enqueue([before, after](const std::atomic_bool &cancel) {
        return illustrate(before, after, cancel, paintBars);
    });
}

void SettingsPreviewModel::cancel()
{
    Q_ASSERT(QThread::currentThread() == thread());
    invalidate();
    emit changed();
}

void SettingsPreviewModel::cancel(quint64 request)
{
    if (m_wanted && request == m_revision)
        cancel();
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

quint64 SettingsPreviewModel::enqueue(Job job)
{
    Q_ASSERT(QThread::currentThread() == thread());
    if (!m_enabled)
        return 0;
    invalidate();
    const auto request = m_revision;
    m_pending = std::move(job);
    m_wanted = true;
    startPending();
    emit changed();
    return request;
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
                m_result.request = revision;
                m_wanted = false;
            }
            startPending();
            emit changed();
        }, Qt::QueuedConnection);
    }));
}

}
