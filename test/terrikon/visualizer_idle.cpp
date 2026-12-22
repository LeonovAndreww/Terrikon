/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "player/player_controller.hpp"
#include "terrikon/audio_visualizer.hpp"
#include "terrikon/diagnostics.hpp"

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QTest>

#include <atomic>
#include <cassert>

// The fixture supplies sound samples, not a running player.
const QMetaObject PlayerController::staticMetaObject = QObject::staticMetaObject;
void PlayerController::playingStateChanged(PlayingState) {}
void PlayerController::inputChanged(bool) {}
void PlayerController::currentMetaChanged(input_item_t *) {}
vlc_player_t *PlayerController::getPlayer() const { return nullptr; }
QUrl PlayerController::getArtwork() const { return {}; }
namespace terrikon {
Diagnostics *Diagnostics::instance() { return nullptr; }
void Diagnostics::visualizerFallback() {}
}

namespace {
class VisualizerFixture : public terrikon::AudioVisualizer
{
public:
    using AudioVisualizer::AudioVisualizer;
    std::atomic_uint paints{0};

#ifndef LEGACY_VISUALIZER
    void playback(bool playing)
    {
        frame.playing = playing;
        if (!playing)
            sound(false);
        refreshFrames();
    }

    void silentFrames()
    {
        sound(false);
        frame.found = true;
    }

    void sound(bool on)
    {
        frame.found = on;
        frame.data = {};
        if (!on)
            return;
        std::fill(std::begin(frame.data.bands), std::end(frame.data.bands), 0.8f);
        std::fill(std::begin(frame.data.wave), std::end(frame.data.wave), 0.5f);
        frame.data.level = 0.6f;
    }
#endif

protected:
    QSGNode *updatePaintNode(QSGNode *node, UpdatePaintNodeData *data) override
    {
        ++paints;
        return AudioVisualizer::updatePaintNode(node, data);
    }

#ifndef LEGACY_VISUALIZER
    AudioFrame readFrame() const override { return frame; }
private:
    AudioFrame frame;
#endif
};

bool waitFor(const std::function<bool()> &condition, int ms = 5000)
{
    QElapsedTimer timer;
    timer.start();
    while (!condition() && timer.elapsed() < ms)
        QTest::qWait(20);
    return condition();
}

bool noMorePaints(VisualizerFixture &visualizer, int ms = 350)
{
    const unsigned before = visualizer.paints;
    QTest::qWait(ms);
    return visualizer.paints == before;
}
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    QQuickWindow window;
    window.resize(320, 200);
    VisualizerFixture visualizer(window.contentItem());
    visualizer.setWidth(280);
    visualizer.setHeight(160);
    visualizer.setStyle(terrikon::Visualizer::Hills);
    window.show();
    assert(QTest::qWaitForWindowExposed(&window));
    assert(waitFor([&] { return visualizer.paints > 0; }));
    QTest::qWait(180);
    assert(noMorePaints(visualizer)); // paused/stopped with no audio
#ifndef LEGACY_VISUALIZER
    assert(visualizer.softwareRenderer());

    visualizer.playback(true);
    visualizer.silentFrames();
    QTest::qWait(180);
    assert(noMorePaints(visualizer, 500)); // silent while playing, across multiple polls
    visualizer.sound(true); // don't signal playback; the low-rate poll must wake it
    assert(waitFor([&] { return visualizer.level() > 0.2; }, 1200));
    const unsigned playingPaints = visualizer.paints;
    visualizer.playback(false);
    QTest::qWait(220);
    assert(visualizer.paints > playingPaints && visualizer.level() > 0.);
    assert(waitFor([&] { return visualizer.level() == 0. && noMorePaints(visualizer, 220); }));

    unsigned before = visualizer.paints;
    visualizer.setColor(Qt::green);
    assert(waitFor([&] { return visualizer.paints > before; }) && noMorePaints(visualizer));
    before = visualizer.paints;
    visualizer.setWidth(260);
    assert(waitFor([&] { return visualizer.paints > before; }) && noMorePaints(visualizer));
    before = visualizer.paints;
    QQuickItem cover(window.contentItem());
    cover.setWidth(60);
    cover.setHeight(60);
    visualizer.setCover(&cover);
    assert(waitFor([&] { return visualizer.paints > before; }) && noMorePaints(visualizer));
    before = visualizer.paints;
    visualizer.setStyle(terrikon::Visualizer::Bars);
    assert(waitFor([&] { return visualizer.paints > before; }) && noMorePaints(visualizer));

    visualizer.playback(true);
    visualizer.sound(true);
    assert(waitFor([&] { return visualizer.level() > 0.2; }, 1200));
    window.hide();
    QTest::qWait(200);
    assert(noMorePaints(visualizer));
    before = visualizer.paints;
    window.show();
    assert(QTest::qWaitForWindowExposed(&window));
    assert(waitFor([&] { return visualizer.paints > before; }));
    visualizer.sound(false); // playback stays true, but there are no samples
    assert(waitFor([&] { return visualizer.level() == 0. && noMorePaints(visualizer, 220); }));
    visualizer.sound(true);
    assert(waitFor([&] { return visualizer.level() > 0.2; }, 1200));
#endif
}
