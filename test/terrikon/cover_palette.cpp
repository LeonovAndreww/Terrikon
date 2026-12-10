#include "../../modules/gui/qt/terrikon/cover_palette.hpp"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QThread>

#include <cassert>
#include <chrono>
#include <future>

using namespace std::chrono_literals;

static void waitFor(const std::function<bool()> &complete)
{
    QElapsedTimer timer;
    timer.start();
    while (!complete() && timer.elapsed() < 3000)
    {
        QCoreApplication::processEvents();
        QThread::msleep(1);
    }
    assert(complete());
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    assert(dir.isValid());
    QImage cover(120, 120, QImage::Format_RGB32);
    cover.fill(Qt::red);
    const auto file = dir.filePath(QStringLiteral("cover.png"));
    assert(cover.save(file));
    bool realDecode = false;
    terrikon::CoverPaletteLoader real;
    real.request(file, [&](auto palette) {
        assert(palette.color.toRgb() == QColor(Qt::red) && !palette.shades.empty());
        realDecode = true;
    });
    waitFor([&] { return realDecode; });

    // Hold the first filesystem read until the interface can queue two newer
    // selections. Only the newest pending path may be read or painted.
    std::promise<void> started, release;
    auto gate = release.get_future();
    auto working = started.get_future();
    std::atomic_int middleReads = 0;
    terrikon::CoverPaletteLoader loader(nullptr, [&](const QString &path) {
        if (path == QStringLiteral("slow"))
        {
            started.set_value();
            gate.wait();
            return terrikon::CoverPalette{QColor(Qt::red), {}};
        }
        if (path == QStringLiteral("intermediate"))
            ++middleReads;
        return terrikon::CoverPalette{QColor(Qt::blue), {}};
    });
    const auto stale = [](auto) { assert(false && "stale palette callback"); };
    loader.request(QStringLiteral("slow"), stale);
    assert(working.wait_for(2s) == std::future_status::ready);
    loader.request(QStringLiteral("intermediate"), stale);
    bool newest = false;
    loader.request(QStringLiteral("newest"), [&](auto palette) {
        assert(palette.color == QColor(Qt::blue) && QThread::currentThread() == app.thread());
        newest = true;
    });
    release.set_value();
    waitFor([&] { return newest; });
    assert(middleReads.load() == 0);

    // Closing and reopening while a read is in flight must neither wait on it
    // nor deliver a colour to the destroyed interface.
    std::promise<void> closingRead, finishClose;
    auto closing = closingRead.get_future();
    auto finish = finishClose.get_future();
    {
        terrikon::CoverPaletteLoader closed(nullptr, [&](const QString &) {
            closingRead.set_value();
            finish.wait();
            return terrikon::CoverPalette{};
        });
        closed.request(QStringLiteral("closing"), stale);
        assert(closing.wait_for(2s) == std::future_status::ready);
    }
    bool reopened = false;
    real.request(file, [&](auto palette) { reopened = palette.color.toRgb() == QColor(Qt::red); });
    finishClose.set_value();
    waitFor([&] { return reopened; });
}
