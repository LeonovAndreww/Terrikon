#!/usr/bin/env python3
"""Check the production tap demand policy using real shared tap state."""
import os
from pathlib import Path
import shlex
import subprocess
from tempfile import TemporaryDirectory

repo = Path(__file__).resolve().parents[2]
src = Path(os.environ.get("VISUALIZER_REPO", str(repo)))
source = (src / "modules/gui/qt/terrikon/audio_visualizer.cpp").read_text()

def method(name):
    begin = source.index("void Visualizer::" + name + "(")
    end = source.index("\n}\n", begin) + 3
    return source[begin:end]

fixture = r'''
#include <QSet>
#include "config.h"
#include <vlc_common.h>
#include "terrikon_tap.h"
#include <cassert>
class AudioVisualizer {};
class vlc_player_t {};
static bool output = false;
static int attempts = 0;
static const char *tapFilter = "terrikon_tap";
int vlc_player_aout_EnableFilter(vlc_player_t *, const char *, bool add)
{
    assert(add);
    ++attempts;
    return output ? 0 : -1;
}
class PlayerController {
public:
    enum PlayingState { PLAYING_STATE_STARTED, PLAYING_STATE_PLAYING,
                        PLAYING_STATE_PAUSED, PLAYING_STATE_STOPPED };
    PlayingState state = PLAYING_STATE_STOPPED;
    PlayingState getPlayingState() const { return state; }
    vlc_player_t *getPlayer() { return &player; }
    vlc_player_t player;
};
struct Interface { PlayerController *p_mainPlayerController = nullptr; };
class Visualizer {
public:
    Interface *m_intf = nullptr;
    terrikon_tap *m_tap = nullptr;
    bool m_analysisEnabled = false;
    bool m_analysisActive = false;
    QSet<const AudioVisualizer *> m_analysisUsers;
    void analysisEnabledChanged() {}
    void setAnalysisEnabled(bool);
    void listen();
    void setAnalysisDemand(const AudioVisualizer *, bool);
};
'''
fixture += method("setAnalysisEnabled") + method("listen")
if "void Visualizer::setAnalysisDemand(" in source:
    fixture += method("setAnalysisDemand")
else:
    fixture += "void Visualizer::setAnalysisDemand(const AudioVisualizer *, bool) {}\n"
fixture += r'''
int main()
{
    terrikon_tap tap{};
    vlc_mutex_init(&tap.lock);
    Visualizer visualizer;
    Interface intf;
    PlayerController controller;
    intf.p_mainPlayerController = &controller;
    visualizer.m_intf = &intf;
    visualizer.m_tap = &tap;
    AudioVisualizer first, second;
    visualizer.setAnalysisEnabled(true);
    assert(!tap.enabled && attempts == 0);
    controller.state = PlayerController::PLAYING_STATE_PLAYING;
    visualizer.listen();
    assert(!tap.enabled && attempts == 0);
    visualizer.setAnalysisDemand(&first, true);
    assert(!tap.enabled && attempts == 1); // no output yet
    output = true;
    visualizer.setAnalysisDemand(&first, true);
    assert(tap.enabled && attempts == 2);
    const auto generation = tap.generation;
    tap.count = 7;
    visualizer.setAnalysisDemand(&second, true);
    visualizer.setAnalysisDemand(&first, false);
    assert(tap.enabled && tap.generation == generation && tap.count == 7);
    visualizer.setAnalysisDemand(&second, false);
    assert(!tap.enabled && tap.generation == generation + 1 && tap.count == 0);
    visualizer.setAnalysisDemand(&first, true);
    assert(tap.enabled);
    controller.state = PlayerController::PLAYING_STATE_PAUSED;
    visualizer.listen();
    assert(!tap.enabled);
    controller.state = PlayerController::PLAYING_STATE_PLAYING;
    visualizer.listen();
    assert(tap.enabled);
    visualizer.setAnalysisEnabled(false);
    assert(!tap.enabled);
    visualizer.setAnalysisDemand(&second, true);
    visualizer.listen();
    assert(!tap.enabled);
    visualizer.setAnalysisEnabled(true);
    assert(tap.enabled);
    intf.p_mainPlayerController = nullptr;
    visualizer.listen();
    assert(!tap.enabled);
}
'''
core = Path(os.environ["VLC_BUILD"])
flags = lambda key, opt: shlex.split(os.environ[key]) if key in os.environ else shlex.split(subprocess.check_output(["pkg-config", opt, "Qt6Core"], text=True))
with TemporaryDirectory() as tmp:
    cpp = Path(tmp) / "test.cpp"
    exe = Path(tmp) / "test"
    cpp.write_text(fixture)
    subprocess.run([os.getenv("CXX", "c++"), "-std=c++17", "-fPIC", "-DHAVE_CONFIG_H",
                    "-I" + str(core), "-I" + str(src / "include"),
                    "-I" + str(src / "modules/audio_filter"),
                    *flags("QT_CFLAGS", "--cflags"), str(cpp),
                    "-L" + str(core / "src"), "-Wl,-rpath," + str(core / "src"),
                    "-lvlccore", *flags("QT_LIBS", "--libs"), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print("Visualizer demand policy: PASS")
