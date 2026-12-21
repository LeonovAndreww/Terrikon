// SPDX-License-Identifier: GPL-2.0-or-later
#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include <vlc_common.h>
#include <vlc_subpicture.h>
#include <vlc_variables.h>

#include "terrikon/settings_preview.hpp"
#include "terrikon/audio_bars_geometry.hpp"

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QPainter>
#include <QQuickPaintedItem>
#include <QQuickWindow>
#include <QTest>

#include <cassert>
#include <cmath>
#include <limits>

extern "C"
{
libvlc_int_t *libvlc_InternalCreate(void);
int libvlc_InternalInit(libvlc_int_t *, int, const char *[]);
void libvlc_InternalCleanup(libvlc_int_t *);
void libvlc_InternalDestroy(libvlc_int_t *);
}

using namespace terrikon;
using Effect = VideoFilterPreview::Effect;

static void ready(const SettingsPreviewModel &model)
{
    QElapsedTimer timer;
    timer.start();
    while (model.busy() && timer.elapsed() < 5000)
        QTest::qWait(10);
    assert(!model.busy());
}

class Comparison : public QQuickPaintedItem
{
public:
    Comparison(QQuickItem *parent, SettingsPreviewResult result)
        : QQuickPaintedItem(parent), m_result(std::move(result))
    {
        setSize({qreal(m_result.before.width() * 2), qreal(m_result.before.height())});
    }
    void paint(QPainter *painter) override
    {
        painter->drawImage(0, 0, m_result.before);
        painter->drawImage(m_result.before.width(), 0, m_result.after);
    }
private:
    SettingsPreviewResult m_result;
};

static void verifyIllustrations()
{
    SettingsPreviewModel model(nullptr, true);
    const auto appPalette = QGuiApplication::palette();

    SubtitleSettingsPreview subtitle;
    subtitle.text = QStringLiteral("A sample subtitle");
    auto hidden = subtitle;
    hidden.enabled = false;
    subtitle.textScale = 150;
    subtitle.background = QColor(0, 0, 0, 210);
    subtitle.outline = Qt::blue;
    model.request(hidden, subtitle);
    ready(model);
    const auto caption = model.result();
    assert(caption.fidelity == SettingsPreviewResult::Fidelity::Illustrative);
    assert(caption.before != caption.after && !caption.after.isNull());
    assert(caption.before.copy(0, 0, 384, 100) == caption.after.copy(0, 0, 384, 100));

    OsdSettingsPreview title;
    title.title = QStringLiteral("Sample title");
    title.alignment = OsdSettingsPreview::alignmentFromVlc(SUBPICTURE_ALIGN_TOP | SUBPICTURE_ALIGN_LEFT);
    assert(title.alignment == (Qt::AlignTop | Qt::AlignLeft));
    auto noTitle = title;
    noTitle.titleTimeoutMs = 0;
    model.request(noTitle, title);
    ready(model);
    const auto osd = model.result();
    assert(osd.fidelity == SettingsPreviewResult::Fidelity::Illustrative);
    assert(osd.before == caption.before && osd.before != osd.after);
    assert(osd.before.pixel(11, 11) != osd.after.pixel(11, 11));
    assert(osd.before.copy(0, 64, 384, 152) == osd.after.copy(0, 64, 384, 152));

    InterfaceSettingsPreview small;
    small.palette.setColor(QPalette::Window, QColor("#e8dfcd"));
    small.palette.setColor(QPalette::Highlight, QColor("#4c8ff0"));
    small.label = QStringLiteral("Sample");
    auto large = small;
    large.scale = 1.8;
    model.request(small, large);
    ready(model);
    const auto scaled = model.result();
    assert(scaled.fidelity == SettingsPreviewResult::Fidelity::Illustrative);
    assert(scaled.before != scaled.after);
    assert(scaled.before.pixelColor(0, 0) == QColor("#e8dfcd"));
    assert(scaled.after.pixelColor(0, 0) == QColor("#e8dfcd"));
    large.palette.setColor(QPalette::Window, QColor("#242424"));
    model.request(small, large);
    ready(model);
    assert(model.result().after.pixelColor(0, 0) == QColor("#242424"));
    assert(QGuiApplication::palette() == appPalette);

    // The same layout formula as the realtime Bars path, with no tap.
    for (const bool fill : {false, true})
    {
        const AudioBarsGeometry bars(384, 216, 64, fill);
        const qreal slot = (384 - 6.) / 64;
        const qreal top = fill ? 216 - 12 : 216 * .24;
        assert(bars.x(19) == 3 + (19 + .5) * slot);
        assert(bars.halfWidth() == std::max(.8, slot * .32));
        assert(bars.tip(.5f) == 214 - 2 - .5f * top);
        assert(bars.peak(.7f) == 214 - 6 - .7f * top);
    }
    AudioBarsSettingsPreview audio;
    audio.low = QColor("#25a9dc");
    audio.high = QColor("#97dc25");
    auto noBars = audio;
    noBars.enabled = false;
    model.request(noBars, audio);
    ready(model);
    const auto spectrum = model.result();
    assert(spectrum.fidelity == SettingsPreviewResult::Fidelity::Illustrative);
    assert(spectrum.before == caption.before && spectrum.after != spectrum.before);
    auto noPeaks = audio;
    noPeaks.showPeaks = false;
    model.request(noPeaks, audio);
    ready(model);
    assert(model.result().before != spectrum.after && model.result().after == spectrum.after);

    // Terms such as subtitle style are not static aliases for filter output:
    // each illustration can be disabled and does not require a VLC instance.
    model.setEnabled(false);
    model.request(hidden, subtitle);
    assert(model.result().after.isNull() && !model.busy());
    qInfo("Settings preview: standalone subtitle, OSD, theme/scale and Bars samples passed");
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    verifyIllustrations();
    auto *instance = libvlc_InternalCreate();
    const char *options[] = {"test", "--ignore-config", "--no-plugins-cache"};
    assert(instance && libvlc_InternalInit(instance, 3, options) == 0);
    auto *parent = reinterpret_cast<vlc_object_t *>(instance);

    {
        assert(var_Create(parent, "brightness", VLC_VAR_FLOAT) == VLC_SUCCESS);
        assert(var_SetFloat(parent, "brightness", 0.25f) == VLC_SUCCESS);
        SettingsPreviewModel model(parent, false);
        const VideoFilterPreview off;
        auto bright = off;
        bright.effect = Effect::Adjust;
        bright.brightness = 1.8;

        model.request(off, bright);
        assert(!model.busy() && model.result().before.isNull());
        model.setEnabled(true);
        model.request(off, bright);
        assert(model.busy());
        ready(model);

        if (app.arguments().contains("--missing-adjust"))
        {
            assert(model.result().error == SettingsPreviewResult::Error::MissingFilter);
            assert(model.result().after.isNull());
        }
        else
        {
            const auto result = model.result();
            assert(result.error == SettingsPreviewResult::Error::None);
            assert(result.fidelity == SettingsPreviewResult::Fidelity::VlcCpuFilter);
            assert(result.before.size() == QSize(384, 216));
            const auto gray = result.before.pixelColor(190, 205);
            assert(std::abs(gray.red() - gray.green()) <= 7 && std::abs(gray.red() - gray.blue()) <= 7);
            assert(result.after.pixelColor(190, 205).red() > gray.red());
            assert(std::abs(var_GetFloat(parent, "brightness") - 0.25) < 1e-6);

            QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
            QQuickWindow window;
            window.resize(result.before.width() * 2, result.before.height());
            new Comparison(window.contentItem(), result);
            window.show();
            QTest::qWait(80);
            const auto rendered = window.grabWindow();
            assert(window.rendererInterface()->graphicsApi() == QSGRendererInterface::Software);
            assert(rendered.pixelColor(190, 205) == result.before.pixelColor(190, 205));
            assert(rendered.pixelColor(190 + result.before.width(), 205) == result.after.pixelColor(190, 205));

            auto invert = off;
            invert.effect = Effect::Invert;
            model.request(off, invert);
            ready(model);
            assert(model.result().after != result.before);
            assert(model.result().fidelity == SettingsPreviewResult::Fidelity::VlcCpuFilter);

            auto sepia = off;
            sepia.effect = Effect::Sepia;
            model.request(off, sepia);
            ready(model);
            const auto sepiaImage = model.result().after;
            assert(!sepiaImage.isNull() && sepiaImage != result.before);

            // Last request wins even if a thread completion is already queued.
            for (int i = 0; i < 60; ++i)
                model.request(off, invert);
            model.request(off, sepia);
            ready(model);
            assert(model.result().after == sepiaImage);

            auto neutral = bright;
            neutral.brightness = 1;
            model.request(off, neutral);
            ready(model);
            const auto adjustedNeutral = model.result().after;
            auto invalid = bright;
            invalid.brightness = std::numeric_limits<double>::quiet_NaN();
            model.request(off, invalid);
            ready(model);
            assert(!adjustedNeutral.isNull() && model.result().after == adjustedNeutral);

            model.request(off, bright);
            model.cancel();
            QTest::qWait(50);
            assert(model.result().after.isNull());
            model.request(off, bright);
            model.setEnabled(false);
            QTest::qWait(50);
            assert(!model.busy() && model.result().after.isNull());
            model.setEnabled(true);
            model.request(off, invert); // destructor joins outstanding work
        }
        var_Destroy(parent, "brightness");
    }
    libvlc_InternalCleanup(instance);
    libvlc_InternalDestroy(instance);
    if (app.arguments().contains("--missing-adjust"))
        qInfo("Settings preview: missing named VLC filter is reported");
    else
        qInfo("Settings preview: real CPU filters, software composition and lifecycle passed");
}
