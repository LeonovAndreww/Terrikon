#include "maininterface/window_geometry.hpp"
#include "widgets/native/qvlcframe.hpp"

#include <QApplication>
#include <QDataStream>
#include <QScreen>
#include <QTemporaryDir>
#include <QWindow>

static void check(bool ok, const char *scenario)
{
    if (!ok)
        qFatal("Window geometry: %s", scenario);
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    using namespace WindowGeometry;
    const QMargins frame(8, 30, 8, 8);
    const QSize min(320, 360), max(16000, 16000);
    const QRect primary(0, 0, 1024, 728); // 40 px taskbar
    const QSize video = videoClientSize(1920, 1080, 1, {0, 70}, clientLimit(primary, frame));
    const QRect fitted = fit(primary, frame, video, min, max, QPoint(210, 150));
    check(primary.contains(fitted.marginsAdded(frame)) && fitted == QRect(8, 83, 1008, 637),
          "wide video near the lower right of a 1024x768 desktop");
    check(fit(primary, frame, {600, 420}, min, max, QPoint(40, 70)) == QRect(40, 70, 600, 420),
          "valid saved client location stays exactly where the user put it");

    const QRect left(-1280, -120, 1280, 964);
    const auto hidpi = videoClientSize(1200, 600, 1.5, {0, 50}, clientLimit(left, frame));
    check(hidpi == QSize(800, 450), "device pixels converted only once; add controls after conversion");
    check(fit(left, frame, hidpi, min, max, QPoint(-900, 20)) == QRect(-900, 20, 800, 450),
          "preserve a valid position on a negative-origin secondary monitor");
    check(left.contains(fit(left, frame, hidpi, min, max, QPoint(1300, 800)).marginsAdded(frame)),
          "recenter an entirely off-screen window");
    const QRect verySmall(-160, 32, 300, 235);
    check(fit(verySmall, frame, {800, 720}, min, max, {}).marginsAdded(frame) == verySmall,
          "area smaller than the preferred UI minimum");
    check(fit(primary, frame, {800, 720}, min, {500, 400}, {}).size() == QSize(500, 400),
          "respect the client maximum");
    check(videoClientSize(720, 1680, 1, {0, 70}, clientLimit(primary, frame)) == QSize(266, 690),
          "tall video keeps its aspect ratio during fit");

    const QTemporaryDir tmp;
    check(tmp.isValid(), "create an isolated settings directory");
    QSettings settings(tmp.filePath("test.ini"), QSettings::IniFormat);
    const auto screens = QGuiApplication::screens();
    const auto secondary = std::find_if(screens.begin(), screens.end(), [](const QScreen *screen) {
        return screen->geometry().x() < 0;
    });
    check(screens.size() == 2 && secondary != screens.end(), "two configured QScreen objects");
    QWindow window(*secondary);
    window.create();
    const QRect work = (*secondary)->availableGeometry();
    const QRect saved(work.topLeft() + QPoint(100, 100), QSize(320, 180));
    window.setGeometry(saved);
    QVLCTools::saveWindowPosition(&settings, &window);
    const auto raw = settings.value("geometry").toByteArray();
    const QRect nativeSaved = window.geometry();
    QWindow restored;
    QVLCTools::restoreWindowPosition(&settings, &restored, {200, 160});
    check(restored.screen() == *secondary && restored.geometry() == window.geometry(),
          "production settings round-trip on the negative-origin QScreen");
    settings.setValue("geometry", raw.chopped(2));
    QVLCTools::restoreWindowPosition(&settings, &window, {200, 160});
    check(window.size() == QSize(200, 160) && work.contains(window.frameGeometry()),
          "truncated settings restore a centered default");
    // Locally override the serialized old screen geometry: target moved since save.
    QByteArray moved;
    QDataStream out(&moved, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_4_0);
    const QPoint delta(0, 800);
    out << quint32(0x1D94200) << quint8(1) << quint8(0)
        << window.screen()->name() << qreal(2.0) << window.screen()->geometry().translated(delta)
        << nativeSaved.topLeft() + delta << nativeSaved.translated(delta) << quint8(0) << quint8(0);
    settings.setValue("geometry", moved);
    QWindow movedRestore;
    QVLCTools::restoreWindowPosition(&settings, &movedRestore, {200, 160});
    check(movedRestore.screen() == *secondary && movedRestore.geometry() == nativeSaved,
          "startup maps saved position relative to a relocated monitor");
    settings.setValue("geometry", moved.chopped(2) + QByteArray::fromHex("0204"));
    QWindow fullscreen;
    QVLCTools::restoreWindowPosition(&settings, &fullscreen, {200, 160});
    check(fullscreen.windowStates().testFlag(Qt::WindowFullScreen) &&
          fullscreen.windowStates().testFlag(Qt::WindowMaximized), "preserve saved fullscreen and maximized flags");
    qInfo("Window geometry tests passed");
}
