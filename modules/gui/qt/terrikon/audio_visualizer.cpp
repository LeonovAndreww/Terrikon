/*****************************************************************************
 * audio_visualizer.cpp: Terrikon's own visualizer, drawn in the interface
 *****************************************************************************
 * Copyright (C) 2026 the Terrikon authors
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

#include "audio_visualizer.hpp"
#include "diagnostics.hpp"
#include "audio_bars_geometry.hpp"
#include <QGuiApplication>
#include <QScreen>
#include "player/player_controller.hpp"
#include "maininterface/mainctx.hpp"


#include <QQuickWindow>
#include <QSettings>
#include <QSGGeometryNode>
#include <QSGVertexColorMaterial>
#include <QImage>
#include <array>
#include <vector>
#include <QColorDialog>
#include <QEvent>
#include <QMetaProperty>
#include <QtMath>
#include <rhi/qrhi.h>

#include <vlc_player.h>
#include <vlc_variables.h>

namespace terrikon {

static const char styleKey[] = "Terrikon/visualizer-style";
static const char videoStyleKey[] = "Terrikon/visualizer-style-video";
static const char backgroundKey[] = "Terrikon/visualizer-background";
static const char miniKey[] = "Terrikon/visualizer-mini";
static const char miniPositionKey[] = "Terrikon/visualizer-mini-position";
static const char miniShapeKey[] = "Terrikon/visualizer-mini-shape";
static const char miniSizeKey[] = "Terrikon/visualizer-mini-size-%1";
static const char colorModeKey[] = "Terrikon/visualizer-color-mode";
static const char customColorKey[] = "Terrikon/visualizer-color";
static const char customColor2Key[] = "Terrikon/visualizer-color2";
static const char tapFilter[] = "terrikon_tap";

Visualizer *Visualizer::s_instance = nullptr;

Visualizer::Visualizer(qt_intf_t *intf, QObject *parent)
    : QObject(parent)
    , m_intf(intf)
{
    s_instance = this;

    /* Lives as long as the process: the filter may still be writing to it
     * while the interface goes away */
    m_tap = new terrikon_tap{};
    vlc_mutex_init(&m_tap->lock);

    libvlc_int_t *libvlc = vlc_object_instance(m_intf);
    var_Create(libvlc, TERRIKON_TAP_VAR, VLC_VAR_ADDRESS);
    var_SetAddress(libvlc, TERRIKON_TAP_VAR, m_tap);

    m_style = qBound(0, m_intf->mainSettings->value(QString::fromLatin1(styleKey), 0).toInt(),
                     StyleCount - 1);
    m_background = qBound(0, m_intf->mainSettings->value(QString::fromLatin1(backgroundKey), 0).toInt(),
                          BackgroundCount - 1);

    m_economyMode = m_intf->mainSettings->value(QStringLiteral("Visualizer/economyMode"), false).toBool();
    m_softBlur = qBound(int(SoftBlurAsk),
                        m_intf->mainSettings->value(QStringLiteral("Visualizer/softBlur"), int(SoftBlurAsk)).toInt(),
                        int(SoftBlurOff));
    m_miniWindow = m_intf->mainSettings->value(QString::fromLatin1(miniKey), false).toBool();
    m_echoes = m_intf->mainSettings->value(QStringLiteral("Visualizer/echoes"), true).toBool();
    m_roundCover = m_intf->mainSettings->value(QStringLiteral("Visualizer/roundCover"), true).toBool();
    m_musicCards = m_intf->mainSettings->value(QStringLiteral("Visualizer/musicCards"), true).toBool();
    m_musicAutoHide = m_intf->mainSettings->value(QStringLiteral("Visualizer/musicAutoHide"), false).toBool();
    m_onTimeLine = m_intf->mainSettings->value(QStringLiteral("Visualizer/onTimeLine"), true).toBool();
    m_bottomGap = m_intf->mainSettings->value(QStringLiteral("Visualizer/bottomGap"), 0).toReal();
    m_hasMiniPosition = m_intf->mainSettings->contains(QString::fromLatin1(miniPositionKey));
    m_miniPosition = m_intf->mainSettings->value(QString::fromLatin1(miniPositionKey), QPoint(-1, -1)).toPoint();
    m_miniShape = qBound(0, m_intf->mainSettings->value(QString::fromLatin1(miniShapeKey), int(Card)).toInt(),
                         MiniShapeCount - 1);

    m_colorMode = qBound(0, m_intf->mainSettings->value(QString::fromLatin1(colorModeKey), int(White)).toInt(),
                         ColorModeCount - 1);
    const QColor custom(m_intf->mainSettings->value(QString::fromLatin1(customColorKey)).toString());
    if (custom.isValid())
        m_customColor = custom;
    const QColor custom2(m_intf->mainSettings->value(QString::fromLatin1(customColor2Key)).toString());
    if (custom2.isValid())
        m_customColor2 = custom2;
    if (auto *player = m_intf->p_mainPlayerController)
    {
        connect(player, &PlayerController::currentMetaChanged, this, &Visualizer::readCoverColor);
        readCoverColor();
        // The audio output may only come with the first playback.
        connect(player, &PlayerController::playingStateChanged, this, &Visualizer::listen);
        connect(player, &PlayerController::inputChanged, this, &Visualizer::listen);
    }

    if (auto *ctx = m_intf->p_mi)
    {
        const auto load = [this, ctx] {
            setAnalysisEnabled(ctx->playerAids().value(QStringLiteral("visualizerAnalysis"), true).toBool());
        };
        connect(ctx, &MainCtx::playerAidsChanged, this, load);
        load();
    }
    else
        setAnalysisEnabled(var_InheritBool(m_intf, "qt-visualizer-audio-analysis"));
}

Visualizer::~Visualizer()
{
    terrikon_tap_SetEnabled(m_tap, false);
    if (s_instance == this)
        s_instance = nullptr;
}

void Visualizer::setAnalysisEnabled(bool enabled)
{
    if (m_analysisEnabled == enabled)
        return;
    m_analysisEnabled = enabled;
    listen();
    emit analysisEnabledChanged();
}

void Visualizer::setSoftBlur(int mode)
{
    mode = qBound(int(SoftBlurAsk), mode, int(SoftBlurOff));
    if (m_softBlur == mode)
        return;
    m_softBlur = mode;
    m_intf->mainSettings->setValue(QStringLiteral("Visualizer/softBlur"), mode);
    emit softBlurChanged();
}

void Visualizer::setEconomyMode(bool enabled)
{
    if (m_economyMode == enabled)
        return;
    m_economyMode = enabled;
    m_intf->mainSettings->setValue(QStringLiteral("Visualizer/economyMode"), enabled);
    emit economyModeChanged();
}

void Visualizer::setEchoes(bool on)
{
    if (on == m_echoes)
        return;
    m_echoes = on;
    m_intf->mainSettings->setValue(QStringLiteral("Visualizer/echoes"), on);
    emit echoesChanged();
}

void Visualizer::setOnTimeLine(bool on)
{
    if (on == m_onTimeLine)
        return;
    m_onTimeLine = on;
    m_intf->mainSettings->setValue(QStringLiteral("Visualizer/onTimeLine"), on);
    emit placeChanged();
}

void Visualizer::setBottomGap(qreal gap)
{
    if (qFuzzyCompare(gap, m_bottomGap))
        return;
    m_bottomGap = gap;
    m_intf->mainSettings->setValue(QStringLiteral("Visualizer/bottomGap"), gap);
    emit placeChanged();
}

void Visualizer::setRoundCover(bool on)
{
    if (on == m_roundCover)
        return;
    m_roundCover = on;
    m_intf->mainSettings->setValue(QStringLiteral("Visualizer/roundCover"), on);
    emit roundCoverChanged();
}

void Visualizer::setStyle(int style)
{
    style = qBound(0, style, StyleCount - 1);
    if (style == m_style)
        return;
    m_style = style;
    m_intf->mainSettings->setValue(QString::fromLatin1(m_forVideo ? videoStyleKey : styleKey), style);
    emit styleChanged();
}

void Visualizer::setForVideo(bool video)
{
    if (video == m_forVideo)
        return;
    m_forVideo = video;
    /* a video starts without one, until chosen for videos */
    m_style = qBound(0, m_intf->mainSettings->value(QString::fromLatin1(video ? videoStyleKey : styleKey), 0).toInt(),
                     StyleCount - 1);
    emit styleChanged();
}

void Visualizer::setMusicCards(bool on)
{
    if (on == m_musicCards)
        return;
    m_musicCards = on;
    m_intf->mainSettings->setValue(QStringLiteral("Visualizer/musicCards"), on);
    emit musicLookChanged();
}

void Visualizer::setMusicAutoHide(bool on)
{
    if (on == m_musicAutoHide)
        return;
    m_musicAutoHide = on;
    m_intf->mainSettings->setValue(QStringLiteral("Visualizer/musicAutoHide"), on);
    emit musicLookChanged();
}

void Visualizer::setMiniWindow(bool on)
{
    if (on == m_miniWindow)
        return;
    m_miniWindow = on;
    m_intf->mainSettings->setValue(QString::fromLatin1(miniKey), on);
    emit miniWindowChanged();
}

QPoint Visualizer::miniClamp(const QPoint &position, const QSize &size) const
{
    const QRect window(position, size);
    const QScreen *best = nullptr;
    qint64 bestArea = -1;
    for (const QScreen *screen : QGuiApplication::screens())
    {
        const QRect seen = screen->geometry().intersected(window);
        const qint64 area = seen.isEmpty() ? 0 : qint64(seen.width()) * seen.height();
        if (area > bestArea)
        {
            best = screen;
            bestArea = area;
        }
    }
    if (!best)
        return position;
    const QRect area = best->availableGeometry();
    return QPoint(std::clamp(position.x(), area.left(), std::max(area.left(), area.right() + 1 - size.width())),
                  std::clamp(position.y(), area.top(), std::max(area.top(), area.bottom() + 1 - size.height())));
}

QPoint Visualizer::miniPlace(const QSize &size) const
{
    if (m_hasMiniPosition)
    {
        /* enough of it on a screen to be grabbed: there, whole and clear
         * of the task bar */
        const QRect window(m_miniPosition, size);
        for (const QScreen *screen : QGuiApplication::screens())
        {
            const QRect seen = screen->availableGeometry().intersected(window);
            if (seen.width() >= 60 && seen.height() >= 40)
                return miniClamp(m_miniPosition, size);
        }
    }
    const QScreen *screen = QGuiApplication::primaryScreen();
    if (!screen)
        return QPoint(0, 0);
    const QRect area = screen->availableGeometry();
    return QPoint(area.right() - size.width() - 40, area.bottom() - size.height() - 40);
}

void Visualizer::setMiniPosition(const QPoint &position)
{
    if (position == m_miniPosition)
        return;
    m_miniPosition = position;
    m_hasMiniPosition = true;
    m_intf->mainSettings->setValue(QString::fromLatin1(miniPositionKey), position);
    emit miniPositionChanged();
}

void Visualizer::setMiniShape(int shape)
{
    shape = qBound(0, shape, MiniShapeCount - 1);
    if (shape == m_miniShape)
        return;
    m_miniShape = shape;
    m_intf->mainSettings->setValue(QString::fromLatin1(miniShapeKey), shape);
    emit miniShapeChanged();
}

QStringList Visualizer::miniShapeNames() const
{
    return { qtr("Card"), qtr("Round"), qtr("Strip"), qtr("Visualization only") };
}

QSize Visualizer::miniSize(int shape) const
{
    static const QSize defaults[MiniShapeCount] = {
        QSize(240, 240), QSize(230, 230), QSize(380, 80), QSize(320, 90)
    };
    shape = qBound(0, shape, MiniShapeCount - 1);
    const QSize size = m_intf->mainSettings->value(QString::fromLatin1(miniSizeKey).arg(shape)).toSize();
    return size.isValid() ? size : defaults[shape];
}

void Visualizer::setMiniSize(int shape, const QSize &size)
{
    if (!size.isValid())
        return;
    m_intf->mainSettings->setValue(QString::fromLatin1(miniSizeKey).arg(qBound(0, shape, MiniShapeCount - 1)), size);
}

void Visualizer::setBackground(int background)
{
    background = qBound(0, background, BackgroundCount - 1);
    if (background == m_background)
        return;
    m_background = background;
    m_intf->mainSettings->setValue(QString::fromLatin1(backgroundKey), background);
    emit backgroundChanged();
}

void Visualizer::setColorMode(int mode)
{
    mode = qBound(0, mode, ColorModeCount - 1);
    if (mode == m_colorMode)
        return;
    m_colorMode = mode;
    m_intf->mainSettings->setValue(QString::fromLatin1(colorModeKey), mode);
    emit colorsChanged();
}

QStringList Visualizer::colorModeNames() const
{
    return { qtr("White"), qtr("Colour of the cover"), qtr("My colour"),
             qtr("Gradient of the cover"), qtr("My gradient"), qtr("Cover colour by height") };
}

void Visualizer::setCustomColor(const QColor &color)
{
    if (!color.isValid() || color == m_customColor)
        return;
    m_customColor = color;
    m_intf->mainSettings->setValue(QString::fromLatin1(customColorKey), color.name());
    emit colorsChanged();
}

void Visualizer::pickCustomColor()
{
    const QColor chosen = QColorDialog::getColor(m_customColor, nullptr, qtr("Colour of the visualization"));
    if (!chosen.isValid())
        return;
    setCustomColor(chosen);
    setColorMode(Custom);
}

void Visualizer::pickCustomGradient()
{
    const QColor first = QColorDialog::getColor(m_customColor, nullptr, qtr("First colour of the gradient"));
    if (!first.isValid())
        return;
    const QColor second = QColorDialog::getColor(m_customColor2, nullptr, qtr("Second colour of the gradient"));
    if (!second.isValid())
        return;
    m_customColor = first;
    m_customColor2 = second;
    m_intf->mainSettings->setValue(QString::fromLatin1(customColorKey), first.name());
    m_intf->mainSettings->setValue(QString::fromLatin1(customColor2Key), second.name());
    if (m_colorMode == CustomGradient)
        emit colorsChanged();
    setColorMode(CustomGradient);
}

QVariantList Visualizer::gradient() const
{
    QVariantList stops;
    if (m_colorMode == CoverGradient && m_coverColors.size() >= 2)
        for (const QColor &color : m_coverColors)
            stops << QVariant::fromValue(color);
    else if (m_colorMode == CustomGradient)
        stops << QVariant::fromValue(m_customColor) << QVariant::fromValue(m_customColor2);
    else if (m_colorMode == CoverHeight)
    {
        /* low bars white, the high ones in the colour of the cover */
        const QColor top = color();
        stops << QVariant::fromValue(QColor(Qt::white))
              << QVariant::fromValue(QColor::fromRgbF(float(top.redF() + (1. - top.redF()) * .45),
                                                      float(top.greenF() + (1. - top.greenF()) * .45),
                                                      float(top.blueF() + (1. - top.blueF()) * .45)))
              << QVariant::fromValue(top);
    }
    return stops;
}

QColor Visualizer::color() const
{
    switch (m_colorMode)
    {
    case CoverHeight:
    case CoverGradient:
        if (!m_coverColors.isEmpty())
            return m_coverColors.first();
        return m_coverColor.isValid() ? m_coverColor : QColor(Qt::white);
    case CustomGradient:
        return m_customColor;
    case CoverColor:
        return m_coverColor.isValid() ? m_coverColor : QColor(Qt::white);
    case Custom:
        return m_customColor;
    default:
        return QColor(Qt::white);
    }
}

/* The second colour, for the tips and the lines: the first one paler */
QColor Visualizer::color2() const
{
    const QColor c = color();
    return QColor::fromRgbF(float(c.redF() + (1. - c.redF()) * .6),
                            float(c.greenF() + (1. - c.greenF()) * .6),
                            float(c.blueF() + (1. - c.blueF()) * .6));
}

void Visualizer::readCoverColor()
{
    const QUrl url = m_intf->p_mainPlayerController->getArtwork();
    if (url == m_coverUrl)
        return;
    m_coverUrl = url;
    m_coverLoader.request(url.isLocalFile() ? url.toLocalFile() : QString(),
                          [this](CoverPalette palette) { applyCoverPalette(std::move(palette)); });
    applyCoverPalette({});
}

void Visualizer::applyCoverPalette(CoverPalette palette)
{
    if (palette.color == m_coverColor && palette.shades == m_coverColors)
        return;
    m_coverColor = std::move(palette.color);
    m_coverColors = std::move(palette.shades);
    if (m_colorMode == CoverColor || m_colorMode == CoverGradient || m_colorMode == CoverHeight)
        emit colorsChanged();
}

QStringList Visualizer::styleNames() const
{
    return { qtr("Off"), qtr("Ring around the cover"), qtr("Bars"), qtr("Wave"), qtr("Hills"),
             qtr("Mirror"), qtr("Line") };
}

QStringList Visualizer::backgroundNames() const
{
    return { qtr("Background: blurred cover"), qtr("Background: black"), qtr("Background: cover") };
}

void Visualizer::setAnalysisDemand(const AudioVisualizer *item, bool wanted)
{
    const bool changed = wanted != m_analysisUsers.contains(item);
    if (wanted)
        m_analysisUsers.insert(item);
    else
        m_analysisUsers.remove(item);
    // The output may not have been ready when first asked. A visible
    // renderer's idle poll can retry, without rebuilding an installed chain.
    if (changed || (wanted && m_analysisEnabled && !m_analysisActive))
        listen();
}

void Visualizer::listen()
{
    // Removing it would restart the filter chain and interrupt the sound.
    // Once installed, an inactive tap instead passes blocks through.
    auto *controller = m_intf->p_mainPlayerController;
    bool active = false;
    if (m_analysisEnabled && !m_analysisUsers.isEmpty() && controller)
    {
        const auto state = controller->getPlayingState();
        if (state == PlayerController::PLAYING_STATE_STARTED
            || state == PlayerController::PLAYING_STATE_PLAYING)
        {
            auto *player = controller->getPlayer();
            active = player && vlc_player_aout_EnableFilter(player, tapFilter, true) == 0;
        }
    }
    m_analysisActive = active;
    terrikon_tap_SetEnabled(m_tap, active);
}

/* Triangles with a colour at each corner, colours premultiplied */
namespace {

using Vertex = QSGGeometry::ColoredPoint2D;

struct Mesh
{
    std::vector<Vertex> v;

    static Vertex at(QPointF p, const QColor &c)
    {
        Vertex x;
        const float a = c.alphaF();
        x.set(float(p.x()), float(p.y()),
              uchar(c.redF() * a * 255.f + .5f), uchar(c.greenF() * a * 255.f + .5f),
              uchar(c.blueF() * a * 255.f + .5f), uchar(a * 255.f + .5f));
        return x;
    }

    void quad(const Vertex &a, const Vertex &b, const Vertex &c, const Vertex &d)
    {
        v.insert(v.end(), {a, b, c, a, c, d});
    }

    void quad(QPointF a, QPointF b, QPointF c, QPointF d,
              const QColor &ca, const QColor &cb, const QColor &cc, const QColor &cd)
    {
        quad(at(a, ca), at(b, cb), at(c, cc), at(d, cd));
    }

    /* A bar from a to b, half as wide as hw, its colour going from ca to cb,
     * with a one pixel soft edge all around instead of antialiasing */
    void bar(QPointF a, QPointF b, qreal hw, const QColor &ca, const QColor &cb)
    {
        QPointF d = b - a;
        qreal len = std::hypot(d.x(), d.y());
        if (len < 0.01)
        {
            d = QPointF(0, -1);
            len = 0;
        }
        else
            d /= len;
        const QPointF n(-d.y(), d.x());
        const qreal hi = std::max(hw - .5, .15);
        const qreal ho = hi + 1;

        const QPointF a1 = a + n * hi, a2 = a - n * hi;
        const QPointF b1 = b + n * hi, b2 = b - n * hi;
        const QPointF oa1 = a - d + n * ho, oa2 = a - d - n * ho;
        const QPointF ob1 = b + d + n * ho, ob2 = b + d - n * ho;
        const QColor none(0, 0, 0, 0);

        const Vertex ia = at(a1, ca), ja = at(a2, ca), ib = at(b1, cb), jb = at(b2, cb);
        const Vertex oa = at(oa1, none), pa = at(oa2, none), ob = at(ob1, none), pb = at(ob2, none);
        quad(ia, ib, jb, ja);
        quad(oa, ob, ib, ia);
        quad(ja, jb, pb, pa);
        quad(pa, oa, ia, ja);
        quad(ib, ob, pb, jb);
    }
};

// Scratch memory belongs to the render node, not the GUI item. Shape
// changes can grow it, but steady playback should not allocate a full
// temporary vertex buffer every frame.
class VisualizerNode final : public QSGGeometryNode
{
public:
    Mesh mesh;
};

constexpr int RingDirections = TERRIKON_TAP_BANDS * 2;
constexpr int RingSegments = 180;

const auto &ringRays()
{
    static const auto rays = [] {
        std::array<QPointF, RingDirections> result;
        const qreal step = 2 * M_PI / RingDirections;
        for (int i = 0; i < RingDirections; ++i)
        {
            const qreal angle = -M_PI / 2 + (i + .5) * step;
            result[i] = QPointF(std::cos(angle), std::sin(angle));
        }
        return result;
    }();
    return rays;
}

const auto &ringEdge()
{
    static const auto directions = [] {
        std::array<QPointF, RingSegments + 1> result;
        for (int i = 0; i <= RingSegments; ++i)
        {
            const qreal angle = 2 * M_PI * i / RingSegments;
            result[i] = QPointF(std::cos(angle), std::sin(angle));
        }
        return result;
    }();
    return directions;
}

QColor mix(const QColor &a, const QColor &b, qreal t, qreal alpha)
{
    t = qBound(0.0, t, 1.0);
    return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * t),
                            float(a.greenF() + (b.greenF() - a.greenF()) * t),
                            float(a.blueF() + (b.blueF() - a.blueF()) * t),
                            float(qBound(0.0, alpha, 1.0)));
}

/* A smooth curve through the band values, n points per band */
QVector<float> smoothCurve(const QVector<float> &in, int n)
{
    QVector<float> out;
    const int count = in.size();
    if (count < 2)
        return in;
    out.reserve((count - 1) * n + 1);
    for (int i = 0; i < count - 1; i++)
    {
        const float p0 = in[std::max(i - 1, 0)], p1 = in[i];
        const float p2 = in[i + 1], p3 = in[std::min(i + 2, count - 1)];
        for (int s = 0; s < n; s++)
        {
            const float t = float(s) / n, t2 = t * t, t3 = t2 * t;
            const float v = .5f * (2 * p1 + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t2
                                   + (-p0 + 3 * p1 - 3 * p2 + p3) * t3);
            out << std::max(v, 0.f);
        }
    }
    out << in.last();
    return out;
}

}

AudioVisualizer::AudioVisualizer(QQuickItem *parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents, true);
    m_bands.fill(0.f, TERRIKON_TAP_BANDS);
    m_peaks.fill(0.f, TERRIKON_TAP_BANDS);
    m_echo1.fill(0.f, TERRIKON_TAP_BANDS);
    m_echo2.fill(0.f, TERRIKON_TAP_BANDS);
    m_wave.fill(0.f, TERRIKON_TAP_WAVE);
    m_clock.start();

    m_kick = new QTimer(this);
    m_kick->setTimerType(Qt::PreciseTimer);
    m_idlePoll = new QTimer(this);
    m_idlePoll->setInterval(200);
    connect(m_idlePoll, &QTimer::timeout, this, [this] { tick(); });
    connect(m_kick, &QTimer::timeout, this, [this] {
        if (!canDraw())
        {
            updateAnalysisDemand(false);
            chooseFrameMode(FrameMode::Off);
            return;
        }
        if (m_economyRendering)
        {
            tick();
            return;
        }
        if (m_clock.elapsed() - m_lastFrameMs < 50)
            return;
        /* noted once it lasts a second: a new window's first frame is late too */
        if (!m_kickNoted && ++m_kicks >= 60)
        {
            m_kickNoted = true;
            if (auto *journal = Diagnostics::instance())
                journal->visualizerFallback();
        }
        tick();
    });
    m_settings = Visualizer::instance();
    if (auto *settings = m_settings.data())
    {
        connect(settings, &Visualizer::economyModeChanged, this, &AudioVisualizer::updateEconomyRendering);
        connect(settings, &Visualizer::echoesChanged, this, &AudioVisualizer::refreshFrames);
        connect(settings, &Visualizer::analysisEnabledChanged, this, &AudioVisualizer::refreshFrames);
        connect(settings, &Visualizer::colorsChanged, this, &AudioVisualizer::refreshFrames);
        auto *player = settings->intf()->p_mainPlayerController;
        connect(player, &PlayerController::playingStateChanged, this, &AudioVisualizer::refreshFrames);
        connect(player, &PlayerController::inputChanged, this, &AudioVisualizer::refreshFrames);
    }
    connect(this, &QQuickItem::windowChanged, this, &AudioVisualizer::observeRenderer);
    observeRenderer(window());
}

AudioVisualizer::~AudioVisualizer()
{
    // QQuickItem can emit windowChanged while its base destructor runs.
    // Stop the render callbacks before the derived state disappears.
    disconnect(this, nullptr, this, nullptr);
    updateAnalysisDemand(false);
    if (m_cover)
        disconnect(m_cover, nullptr, this, nullptr);
    if (m_observedWindow)
        m_observedWindow->removeEventFilter(this);
    disconnect(m_rendererConnection);
    disconnect(m_invalidationConnection);
    chooseFrameMode(FrameMode::Off);
}

void AudioVisualizer::setStyle(int style)
{
    if (style == m_style)
        return;
    m_style = style;
    emit styleChanged();
    refreshFrames();
}

void AudioVisualizer::setByHeight(bool on)
{
    if (on == m_byHeight)
        return;
    m_byHeight = on;
    emit colorChanged();
    refreshFrames();
}

void AudioVisualizer::setFill(bool fill)
{
    if (fill == m_fill)
        return;
    m_fill = fill;
    emit fillChanged();
    refreshFrames();
}

void AudioVisualizer::setBottomRadius(qreal radius)
{
    if (qFuzzyCompare(radius, m_bottomRadius))
        return;
    m_bottomRadius = radius;
    emit bottomRadiusChanged();
    refreshFrames();
}

void AudioVisualizer::setColor(const QColor &color)
{
    if (color == m_color)
        return;
    m_color = color;
    emit colorChanged();
    refreshFrames();
}

QVariantList AudioVisualizer::gradient() const
{
    QVariantList stops;
    for (const QColor &color : m_stops)
        stops << QVariant::fromValue(color);
    return stops;
}

void AudioVisualizer::setGradient(const QVariantList &gradient)
{
    QVector<QColor> stops;
    for (const QVariant &stop : gradient)
    {
        const QColor color = stop.value<QColor>();
        if (color.isValid())
            stops << color;
    }
    if (stops == m_stops)
        return;
    m_stops = stops;
    emit colorChanged();
    refreshFrames();
}

QColor AudioVisualizer::tint(qreal t) const
{
    if (m_stops.size() < 2)
        return m_color;
    t = qBound(0.0, t, 1.0) * (m_stops.size() - 1);
    const int i = std::min(int(t), int(m_stops.size()) - 2);
    return mix(m_stops[i], m_stops[i + 1], t - i, 1.0);
}

QColor AudioVisualizer::paleTint(qreal t) const
{
    if (m_stops.size() < 2)
        return m_color2;
    if (m_byHeight)   /* the height gives the shade already */
        return tint(t);
    const QColor c = tint(t);
    return QColor::fromRgbF(float(c.redF() + (1. - c.redF()) * .6),
                            float(c.greenF() + (1. - c.greenF()) * .6),
                            float(c.blueF() + (1. - c.blueF()) * .6));
}

void AudioVisualizer::setColor2(const QColor &color)
{
    if (color == m_color2)
        return;
    m_color2 = color;
    emit colorChanged();
    refreshFrames();
}

void AudioVisualizer::setCover(QQuickItem *cover)
{
    if (cover == m_cover)
        return;
    if (m_cover)
        disconnect(m_cover, nullptr, this, nullptr);
    m_cover = cover;
    if (cover)
    {
        connect(cover, &QQuickItem::xChanged, this, &AudioVisualizer::refreshCover);
        connect(cover, &QQuickItem::yChanged, this, &AudioVisualizer::refreshCover);
        connect(cover, &QQuickItem::widthChanged, this, &AudioVisualizer::refreshCover);
        connect(cover, &QQuickItem::heightChanged, this, &AudioVisualizer::refreshCover);
        connect(cover, &QQuickItem::visibleChanged, this, &AudioVisualizer::refreshCover);
        connect(cover, &QObject::destroyed, this, &AudioVisualizer::refreshCover);
        const auto slot = metaObject()->method(metaObject()->indexOfSlot("refreshCover()"));
        for (auto name : {"paintedWidth", "paintedHeight"})
        {
            const int index = cover->metaObject()->indexOfProperty(name);
            if (index >= 0)
            {
                const auto signal = cover->metaObject()->property(index).notifySignal();
                if (signal.isValid())
                    QObject::connect(cover, signal, this, slot, Qt::UniqueConnection);
            }
        }
    }
    emit coverChanged();
    refreshCover();
}

void AudioVisualizer::observeRenderer(QQuickWindow *win)
{
    chooseFrameMode(FrameMode::Off);
    if (m_observedWindow)
        m_observedWindow->removeEventFilter(this);
    m_observedWindow = win;
    if (win)
        win->installEventFilter(this);
    disconnect(m_rendererConnection);
    disconnect(m_invalidationConnection);
    ++m_rendererGeneration;
    m_rendererKnown = false;
    if (m_softwareRenderer)
    {
        m_softwareRenderer = false;
        emit softwareRendererChanged();
    }
    updateEconomyRendering();
    if (!win)
    {
        refreshFrames();
        return;
    }

    // At synchronization the render thread owns the graphics context and
    // Qt blocks the GUI thread. Publish the result to QML on the GUI thread.
    m_rendererConnection = connect(win, &QQuickWindow::beforeSynchronizing, this, [this, win] {
        if (m_rendererKnown)
            return;
        bool software = win->rendererInterface()->graphicsApi() == QSGRendererInterface::Software;
        if (!software)
        {
            const auto *rhi = win->rhi();
            if (!rhi)
                return;
            const auto driver = rhi->driverInfo();
            const auto name = driver.deviceName.toLower();
            // OpenGL does not expose a QRhi device type, even for Mesa's
            // software renderer; the initialized renderer name does.
            software = driver.deviceType == QRhiDriverInfo::CpuDevice
                || name.contains("llvmpipe") || name.contains("softpipe")
                || name.contains("swiftshader") || name.contains("microsoft basic render driver");
        }
        m_rendererKnown = true;
        const auto generation = m_rendererGeneration;
        QMetaObject::invokeMethod(this, [this, generation, software] {
            if (generation != m_rendererGeneration)
                return;
            if (m_softwareRenderer != software)
            {
                m_softwareRenderer = software;
                emit softwareRendererChanged();
            }
            updateEconomyRendering();
        }, Qt::QueuedConnection);
    }, Qt::DirectConnection);
    const auto generation = m_rendererGeneration;
    m_invalidationConnection = connect(win, &QQuickWindow::sceneGraphInvalidated, this, [this, generation] {
        if (generation == m_rendererGeneration)
            m_rendererKnown = false;
    }, Qt::QueuedConnection);
    refreshFrames();
}

void AudioVisualizer::updateEconomyRendering()
{
    const auto *settings = Visualizer::instance();
    const bool economy = m_softwareRenderer || (settings && settings->economyMode());
    if (m_economyRendering == economy)
        return;
    m_economyRendering = economy;
    chooseFrameMode(FrameMode::Off);
    refreshFrames();
    emit economyRenderingChanged();
}

void AudioVisualizer::itemChange(ItemChange change, const ItemChangeData &value)
{
    QQuickItem::itemChange(change, value);
    if (change == ItemSceneChange || change == ItemVisibleHasChanged)
        refreshFrames();
}

void AudioVisualizer::geometryChange(const QRectF &next, const QRectF &old)
{
    QQuickItem::geometryChange(next, old);
    refreshFrames();
}

bool AudioVisualizer::eventFilter(QObject *object, QEvent *event)
{
    if (object == m_observedWindow
            && (event->type() == QEvent::Expose || event->type() == QEvent::WindowStateChange
                || event->type() == QEvent::Show || event->type() == QEvent::Hide))
        QMetaObject::invokeMethod(this, &AudioVisualizer::refreshFrames, Qt::QueuedConnection);
    return QQuickItem::eventFilter(object, event);
}

bool AudioVisualizer::canDraw() const
{
    return window() && window()->isVisible() && window()->isExposed()
        && window()->visibility() != QWindow::Minimized
        && isVisible() && m_style != Visualizer::Off && width() > 0 && height() > 0;
}

void AudioVisualizer::updateAnalysisDemand(bool wanted)
{
    m_analysisWanted = wanted;
    if (m_settings)
        m_settings->setAnalysisDemand(this, wanted);
}

void AudioVisualizer::chooseFrameMode(FrameMode mode)
{
    if (mode == m_frameMode)
        return;
    m_frameMode = mode;
    disconnect(m_frameConnection);
    const auto generation = ++m_frameGeneration;
    m_kick->stop();
    m_idlePoll->stop();
    if (mode == FrameMode::Poll)
        m_idlePoll->start();
    else if (mode == FrameMode::Animate)
    {
        m_lastFrameMs = m_clock.elapsed();
        m_kicks = 0;
        m_kick->start(m_economyRendering ? 67 : 16);
        if (!m_economyRendering)
            m_frameConnection = connect(window(), &QQuickWindow::frameSwapped,
                this, [this, generation] {
                    if (generation == m_frameGeneration)
                        onFrame();
                }, Qt::QueuedConnection);
    }
}

void AudioVisualizer::onFrame()
{
    m_lastFrameMs = m_clock.elapsed();
    m_kicks = 0;
    tick();
}

void AudioVisualizer::refreshCover()
{
    refreshFrames();
}

void AudioVisualizer::refreshFrames()
{
    if (!m_kick)
        return;
    if (m_style == Visualizer::Off)
        update(); // remove any previously drawn mesh
    tick(true);
}

void AudioVisualizer::tick(bool redraw)
{
    const bool drawable = canDraw();
    updateAnalysisDemand(drawable);
    if (!drawable)
    {
        chooseFrameMode(FrameMode::Off);
        return;
    }

    const AudioFrame audio = readFrame();
    const bool wasAnimating = m_frameMode == FrameMode::Animate;
    if (!wasAnimating)
        m_lastMs = m_clock.elapsed() - 16;
    const bool motion = sample(audio);
    chooseFrameMode(motion ? FrameMode::Animate : audio.playing ? FrameMode::Poll : FrameMode::Off);
    // Without audio, a slow poll can detect playback resuming but it
    // must not request a frame. Paint one final frame as the decay ends.
    if (redraw || wasAnimating || motion)
        update();
}

AudioVisualizer::AudioFrame AudioVisualizer::readFrame() const
{
    AudioFrame audio;
    const auto *settings = Visualizer::instance();
    if (!settings || !settings->analysisEnabled())
        return audio;
    auto *controller = settings->intf()->p_mainPlayerController;
    if (!controller)
        return audio;

    vlc_player_t *player = controller->getPlayer();
    vlc_tick_t time;
    {
        vlc_player_locker lock{ player };
        time = vlc_player_GetTime(player);
        audio.playing = vlc_player_GetState(player) == VLC_PLAYER_STATE_PLAYING
                     && !vlc_player_IsPaused(player);
    }

    terrikon_tap *tap = settings->tap();
    if (audio.playing && time != VLC_TICK_INVALID && tap)
    {
        const vlc_tick_t want = time + VLC_TICK_0;
        vlc_mutex_locker lock{ &tap->lock };
        if (!tap->enabled || !tap->count || vlc_tick_now() - tap->last_publish > VLC_TICK_FROM_MS(500))
            return audio;
        const terrikon_tap_frame *best = nullptr;
        const terrikon_tap_frame *newest = nullptr;
        for (unsigned i = 0; i < tap->count; i++)
        {
            const unsigned idx = (tap->head + TERRIKON_TAP_RING - 1 - i) % TERRIKON_TAP_RING;
            const terrikon_tap_frame *f = &tap->ring[idx];
            if (!newest)
                newest = f;
            if (f->ts != VLC_TICK_INVALID && f->ts <= want)
            {
                best = f;
                break;
            }
        }
        /* Too old to be what is heard now: the stream times are not the
         * playing times, take what is about a quarter second old */
        if (best && want - best->ts > VLC_TICK_FROM_MS(300))
            best = nullptr;
        if (!best && newest && tap->count > 12)
        {
            const bool farAhead = newest->ts == VLC_TICK_INVALID
                               || newest->ts > want + VLC_TICK_FROM_SEC(5);
            const bool farBehind = newest->ts < want - VLC_TICK_FROM_SEC(5);
            if (farAhead || farBehind)
                best = &tap->ring[(tap->head + TERRIKON_TAP_RING - 12) % TERRIKON_TAP_RING];
        }
        if (best)
        {
            audio.data = *best;
            audio.found = true;
        }
    }
    return audio;
}

bool AudioVisualizer::sample(const AudioFrame &audio)
{
    const qint64 now = m_clock.elapsed();
    const float dt = float(std::clamp<qint64>(now - m_lastMs, 1, 100));
    m_lastMs = now;

    m_coverRect = QRectF();
    if (m_cover && m_cover->isVisible())
    {
        const qreal pw = m_cover->property("paintedWidth").toReal();
        const qreal ph = m_cover->property("paintedHeight").toReal();
        if (pw > 0 && ph > 0)
            m_coverRect = mapRectFromItem(m_cover, QRectF((m_cover->width() - pw) / 2,
                                                          (m_cover->height() - ph) / 2, pw, ph));
    }

    const auto &target = audio.data.bands;
    const auto &wave = audio.data.wave;
    const float level = audio.data.level;
    const float rise = 1.f - std::pow(.35f, dt / 16.f);
    const float fall = 1.f - std::pow(.82f, dt / 16.f);
    const float echoRise1 = 1.f - std::pow(.93f, dt / 16.f);
    const float echoRise2 = 1.f - std::pow(.97f, dt / 16.f);
    constexpr float floor = 1.f / 1024.f;
    bool motion = false;
    const auto settled = [&motion](float &value, float target = 0.f) {
        if (std::abs(target) > floor || std::abs(value) > floor)
            motion = true;
        else
            value = 0.f;
    };
    for (int b = 0; b < TERRIKON_TAP_BANDS; b++)
    {
        float &v = m_bands[b];
        v += (target[b] - v) * (target[b] > v ? rise : fall);
        float &p = m_peaks[b];
        p = v > p ? v : std::max(v, p - dt * .0005f);
        m_echo1[b] += (v - m_echo1[b]) * echoRise1;
        m_echo2[b] += (v - m_echo2[b]) * echoRise2;
        settled(v, target[b]);
        settled(p);
        settled(m_echo1[b]);
        settled(m_echo2[b]);
    }
    const float waveDecay = std::pow(.85f, dt / 16.f);
    for (int i = 0; i < TERRIKON_TAP_WAVE; i++)
    {
        m_wave[i] = audio.found ? m_wave[i] + (wave[i] - m_wave[i]) * .6f : m_wave[i] * waveDecay;
        settled(m_wave[i], wave[i]);
    }

    const float levelDecay = 1.f - std::pow(level > m_level ? .5f : .9f, dt / 16.f);
    float newLevel = float(m_level) + (level - float(m_level)) * levelDecay;
    settled(newLevel, level);
    if (newLevel != m_level)
    {
        const auto delta = std::abs(newLevel - m_level);
        m_level = newLevel;
        if (newLevel == 0.f || delta > 1e-4)
            emit levelChanged();
    }
    return motion;
}

QSGNode *AudioVisualizer::updatePaintNode(QSGNode *old, UpdatePaintNodeData *)
{
    auto *node = static_cast<VisualizerNode *>(old);
    if (!node)
    {
        node = new VisualizerNode;
        auto *geometry = new QSGGeometry(QSGGeometry::defaultAttributes_ColoredPoint2D(), 0);
        geometry->setDrawingMode(QSGGeometry::DrawTriangles);
        node->setGeometry(geometry);
        node->setFlag(QSGNode::OwnsGeometry);
        node->setMaterial(new QSGVertexColorMaterial);
        node->setFlag(QSGNode::OwnsMaterial);
    }

    auto &mesh = node->mesh;
    mesh.v.clear();
    if (m_style == Visualizer::Off && mesh.v.capacity())
        std::vector<Vertex>().swap(mesh.v);
    const qreal w = width(), h = height();
    const int bands = TERRIKON_TAP_BANDS;
    /* What is drawn besides the main shape: the peaks, the glow, the thin
     * circle, the hills of a moment ago */
    const Visualizer *settings = Visualizer::instance();
    const bool extras = !settings || settings->echoes();

    switch (m_style)
    {
    case Visualizer::Ring:
    {
        QPointF c(w / 2, h / 2);
        qreal r0 = std::min(w, h) * (m_fill ? .27 : .2);
        if (m_coverRect.isValid() && !m_coverRect.isEmpty())
        {
            c = m_coverRect.center();
            /* Around a square cover; across a wide one, behind its sides */
            r0 = std::sqrt(m_coverRect.width() * m_coverRect.height()) / 2 * 1.06 + 6;
        }
        const int count = RingDirections;
        const qreal step = 2 * M_PI / count;
        const auto &rays = ringRays();
        const qreal hw = std::max(1.2, r0 * step * .3);
        const qreal room = std::min({ c.x(), w - c.x(), c.y(), h - c.y() }) - r0 - 12;
        const qreal reach = std::min(r0 * .5, room);
        for (int i = 0; i < count; i++)
        {
            const int b = i < bands ? i : count - 1 - i;
            const float v = m_bands[b];
            const QPointF dir = rays[i];
            const qreal len = 3 + v * std::max(reach, 8.0);
            /* from the top both ways, as the bands */
            const qreal t = along(qreal(b) / (bands - 1), v);
            const QColor k1 = tint(t), k2 = paleTint(t);
            mesh.bar(c + dir * r0, c + dir * (r0 + len), hw,
                     mix(k1, k2, v * .3, .9), mix(k1, k2, v, .95));
            if (!extras)
                continue;
            const qreal pr = r0 + 3 + m_peaks[b] * std::max(reach, 8.0) + 4;
            mesh.bar(c + dir * pr, c + dir * (pr + 1), hw * .8,
                     mix(k2, k2, 0, .7), mix(k2, k2, 0, .7));
        }
        /* A thin circle that brightens with the loudness */
        const QColor line = mix(m_color2, m_color, .3, .2 + m_level * .6);
        const int seg = extras ? RingSegments : 0;
        const auto &edge = ringEdge();
        for (int i = 0; i < seg; i++)
        {
            const qreal r = r0 - 4;
            const qreal f = qreal(i) / seg, t = f < .5 ? 2 * f : 2 * (1 - f);
            const QColor ln = m_stops.size() < 2 ? line : mix(paleTint(t), tint(t), .3, line.alphaF());
            mesh.bar(c + edge[i] * r, c + edge[i + 1] * r, 1, ln, ln);
        }
        break;
    }
    case Visualizer::Bars:
    {
        const AudioBarsGeometry geometry(w, h, bands, m_fill);
        const qreal hw = geometry.halfWidth();
        for (int b = 0; b < bands; b++)
        {
            const qreal x = geometry.x(b);
            const float v = m_bands[b];
            const qreal y = geometry.tip(v);
            const qreal t = along(qreal(b) / (bands - 1), v);
            const QColor k1 = tint(t), k2 = paleTint(t);
            mesh.bar(QPointF(x, geometry.base()), QPointF(x, y), hw,
                     mix(k1, k1, 0, .4), mix(k1, k2, v, .75));
            if (!extras)
                continue;
            const qreal py = geometry.peak(m_peaks[b]);
            mesh.bar(QPointF(x, py), QPointF(x, py - 1.5), hw,
                     mix(k2, k2, 0, .8), mix(k2, k2, 0, .8));
        }
        break;
    }
    case Visualizer::Wave:
    {
        const qreal amp = m_fill ? h * .3 : h * .09;
        const qreal mid = m_fill ? h / 2 : h - amp * 1.4 - 6;
        const qreal margin = m_fill ? 4 : 0; // edge to edge in the player
        const int n = TERRIKON_TAP_WAVE;
        const qreal dx = (w - 2 * margin) / (n - 1);
        auto point = [&](int i) {
            /* Quieter towards both ends, so the line comes out of nothing */
            const qreal edge = std::sin(M_PI * i / (n - 1));
            return QPointF(margin + i * dx, mid - m_wave[i] * amp * 2.2 * edge);
        };
        const QColor glow = mix(m_color, m_color, 0, .16 + m_level * .2);
        const QColor core = mix(m_color, m_color2, m_level, .95);
        /* by height: how far the line is from its middle */
        auto waveAt = [&](int i) { return along(qreal(i) / (n - 1), std::abs(m_wave[i]) * 2.2); };
        for (int i = 0; extras && i < n - 1; i++)
        {
            const QColor g = mix(tint(waveAt(i)), m_color, 0, glow.alphaF());
            mesh.bar(point(i), point(i + 1), 5, g, g);
        }
        for (int i = 0; i < n - 1; i++)
        {
            const qreal t = waveAt(i);
            const QColor k = m_stops.size() < 2 ? core : mix(tint(t), paleTint(t), m_level, .95);
            mesh.bar(point(i), point(i + 1), 1.4, k, k);
        }
        break;
    }
    case Visualizer::Hills:
    {
        const qreal top = m_fill ? h * .8 : h * .28;
        const qreal base = h;
        const struct { const QVector<float> *values; qreal alpha; qreal lift; } layers[] = {
            { &m_echo2, .14, 1.15 }, { &m_echo1, .22, 1.05 }, { &m_bands, .4, 1.0 },
        };
        for (const auto &layer : layers)
        {
            if (!extras && layer.values != &m_bands)
                continue;
            const QVector<float> curve = smoothCurve(*layer.values, 4);
            const int n = curve.size();
            const qreal dx = w / (n - 1);
            for (int i = 0; i < n - 1; i++)
            {
                const qreal t = along(qreal(i) / (n - 1), curve[i] * layer.lift);
                const QColor k1 = tint(t), k2 = paleTint(t);
                const QColor hi = mix(k1, k2, .2, layer.alpha);
                const QColor lo = mix(k1, k1, 0, layer.alpha * .15);
                const QPointF p0(i * dx, base - 2 - curve[i] * top * layer.lift);
                const QPointF p1((i + 1) * dx, base - 2 - curve[i + 1] * top * layer.lift);
                mesh.quad(p0, p1, QPointF(p1.x(), base), QPointF(p0.x(), base), hi, hi, lo, lo);
                mesh.bar(p0, p1, .9, mix(k2, k2, 0, layer.alpha + .2),
                         mix(k2, k2, 0, layer.alpha + .2));
            }
        }
        break;
    }
    case Visualizer::Mirror:
    {
        /* The spectrum both ways from a middle line, low in the middle */
        const qreal half = m_fill ? h / 2 - 3 : h * .11;
        const qreal mid = m_fill ? h / 2 : h - half - 6;
        const qreal margin = 3; // to the edges, as the others
        const int count = bands * 2;
        const qreal slot = (w - 2 * margin) / count;
        const qreal hw = std::max(.8, slot * .3);
        for (int i = 0; i < count; i++)
        {
            const int b = i < bands ? bands - 1 - i : i - bands;
            const float v = m_bands[b];
            const qreal x = margin + (i + .5) * slot;
            const qreal len = 1 + v * half;
            const qreal t = along(qreal(i) / (count - 1), v);
            const QColor tip = mix(tint(t), paleTint(t), v, .9);
            const QColor core = mix(tint(t), tint(t), 0, .55);
            mesh.bar(QPointF(x, mid), QPointF(x, mid - len), hw, core, tip);
            mesh.bar(QPointF(x, mid), QPointF(x, mid + len), hw, core, tip);
        }
        break;
    }
    case Visualizer::Line:
    {
        /* The spectrum as one bare line, nothing filled */
        const qreal top = m_fill ? h - 10 : h * .26;
        const qreal base = h - 5;
        const QVector<float> curve = smoothCurve(m_bands, 4);
        const int n = curve.size();
        const qreal margin = m_fill ? 4 : 0; // edge to edge in the player
        const qreal dx = (w - 2 * margin) / (n - 1);
        auto point = [&](int i) { return QPointF(margin + i * dx, base - curve[i] * top); };
        const QColor glow = mix(m_color, m_color, 0, .15 + m_level * .2);
        const QColor core = mix(m_color, m_color2, m_level, .95);
        for (int i = 0; extras && i < n - 1; i++)
        {
            const QColor g = mix(tint(along(qreal(i) / (n - 1), curve[i])), m_color, 0, glow.alphaF());
            mesh.bar(point(i), point(i + 1), 4, g, g);
        }
        for (int i = 0; i < n - 1; i++)
        {
            const qreal t = along(qreal(i) / (n - 1), curve[i]);
            const QColor k = m_stops.size() < 2 ? core : mix(tint(t), paleTint(t), m_level, .95);
            mesh.bar(point(i), point(i + 1), 1.3, k, k);
        }
        break;
    }
    default:
        break;
    }

    /* Inside the rounded bottom corners: a point beyond the curve goes on it */
    if (m_bottomRadius > 0)
    {
        const qreal r = std::min({ m_bottomRadius, w / 2, h });
        for (Vertex &p : mesh.v)
        {
            qreal x = std::clamp<qreal>(p.x, 0, w), y = std::clamp<qreal>(p.y, 0, h);
            if (y > h - r && (x < r || x > w - r))
            {
                const QPointF c(x < r ? r : w - r, h - r);
                const qreal dx = x - c.x(), dy = y - c.y();
                const qreal d = std::hypot(dx, dy);
                if (d > r)
                {
                    x = c.x() + dx * r / d;
                    y = c.y() + dy * r / d;
                }
            }
            p.x = float(x);
            p.y = float(y);
        }
    }

    QSGGeometry *geometry = node->geometry();
    const auto vertexCount = static_cast<int>(mesh.v.size());
    if (geometry->vertexCount() != vertexCount)
        geometry->allocate(vertexCount);
    if (!mesh.v.empty())
        std::copy(mesh.v.cbegin(), mesh.v.cend(), geometry->vertexDataAsColoredPoint2D());
    node->markDirty(QSGNode::DirtyGeometry);
    return node;
}

}
