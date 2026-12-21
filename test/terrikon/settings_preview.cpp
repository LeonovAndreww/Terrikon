// SPDX-License-Identifier: GPL-2.0-or-later
#include <vlc_common.h>
#include <vlc_variables.h>

#include "terrikon/settings_preview.hpp"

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

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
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
    qInfo("Settings preview: real CPU filters, software composition and lifecycle passed");
}
