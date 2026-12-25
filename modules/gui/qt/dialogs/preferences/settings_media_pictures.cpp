// SPDX-License-Identifier: GPL-2.0-or-later
#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "settings_pictures.hpp"
#include "settings_scene.hpp"

#include <QDir>
#include <QStandardPaths>

#include <algorithm>
#include <array>
#include <cmath>

namespace prefs
{
namespace
{

using P = SettingPicture;
constexpr double pi = 3.14159265358979;

// A sound wave as a filled shape. `loud` is the share of the height at a
// place from 0 to 1.
template <typename Loudness>
void sound(Scene &s, const QRectF &r, const QColor &color, Loudness loud)
{
    for (qreal x = 0; x < r.width(); x += 3)
    {
        const qreal h = std::max(1., loud(x / r.width()) * (.62 + .38 * std::sin(x * 1.9)) * r.height() / 2);
        s.line({r.x() + x, r.center().y() - h}, {r.x() + x, r.center().y() + h}, color, 1.8);
    }
}

void drawSound(Scene &s, P picture, const QVariant &value, const PictureContext &context)
{
    s.backdrop();
    if (picture == P::KeepPitch)
    {
        // The same sound at normal and at double speed: half as long, and
        // with waves of the same length or half as long.
        const auto tone = [&s](const QRectF &r, qreal wave, const QColor &color) {
            QPolygonF points;
            for (qreal x = 0; x <= r.width(); x += .5)
                points << QPointF(r.x() + x, r.center().y() - std::sin(x / wave * 2 * pi)
                                               * std::sin(x / r.width() * pi) * r.height() / 2);
            s.p.setBrush(Qt::NoBrush);
            s.p.setPen(QPen(color, 2.5));
            s.p.drawPolyline(points);
        };
        s.label({8, 26, 44, 40}, QStringLiteral("1\u00d7"), s.text, 22);
        s.label({8, 112, 44, 40}, QStringLiteral("2\u00d7"), s.text, 22);
        tone({60, 14, 244, 64}, 20, s.soft);
        tone({60, 100, 122, 64}, value.toBool() ? 20 : 10, s.accent);
        return;
    }
    if (picture == P::ReplayGain)
    {
        // Two songs of an album and one of another, before and after.
        static constexpr std::array<qreal, 3> loud {.35, .7, 1};
        for (int i = 0; i < 3; ++i)
        {
            const QString mode = value.toString();
            const qreal gain = mode == QLatin1String("track") ? .55 / loud[i]
                             : mode == QLatin1String("album") ? (i < 2 ? .55 / .525 : .55) : 1;
            const qreal x = 14. + 102 * i;
            sound(s, {x, 16, 88, 104}, gain == 1 ? s.soft : s.accent,
                  [&](qreal) { return loud[i] * gain; });
            s.film({x + 26, 132, 36, 36}, i < 2 ? 1 : 3, 4);
        }
        return;
    }
    const bool on = picture == P::NormalizeLevel || value.toBool();
    const double number = picture == P::NormalizeLevel ? value.toDouble() : context.normalizationLevel;
    const qreal level = std::clamp(number / 4, .08, .95);
    const QRectF r(16, 16, 288, 148);
    sound(s, r, on ? s.accent : s.soft, [&](qreal x) {
        static constexpr std::array<qreal, 5> loud {.3, .95, .45, 1, .2};
        const qreal here = loud[std::min(4, int(x * 5))];
        return on ? std::min(here, level) : here;
    });
    if (on)
        for (int side : {-1, 1})
        {
            const qreal y = r.center().y() + side * level * r.height() / 2;
            s.p.setPen(QPen(s.text, 1.5, Qt::DashLine));
            s.p.drawLine(QPointF(8, y), QPointF(312, y));
        }
}

QImage film(int shift, const QSize &size)
{
    QImage image(size, QImage::Format_RGB32);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(size.width() / Scene::W, size.height() / Scene::H);
    Scene scene(painter, {});
    scene.film(Scene::full());
    // Something that moves: a bus.
    painter.translate(shift, 0);
    scene.box({70, 72, 130, 70}, QColor(0xd1, 0x34, 0x38), 10);
    for (int i = 0; i < 3; ++i)
        scene.box({82. + 38 * i, 84, 30, 24}, QColor(0xe8f2fa), 3);
    for (int i = 0; i < 2; ++i)
        scene.box({86. + 74 * i, 128, 26, 26}, QColor(0x202020), 13);
    return image;
}

QRgb blend(QRgb a, QRgb b, qreal share)
{
    const auto mix = [share](int x, int y) { return qRound(x + (y - x) * share); };
    return qRgb(mix(qRed(a), qRed(b)), mix(qGreen(a), qGreen(b)), mix(qBlue(a), qBlue(b)));
}

// Two half pictures taken one after the other, put together line by line as
// the filters of the deinterlace module do it.
QImage fields(const QString &mode)
{
    const QSize size(160, 90);
    const QImage first = film(0, size), second = film(18, size);
    QImage woven = first;
    for (int y = 1; y < size.height(); y += 2)
        std::copy_n(reinterpret_cast<const QRgb *>(second.constScanLine(y)), size.width(),
                    reinterpret_cast<QRgb *>(woven.scanLine(y)));
    if (mode.isEmpty())
        return woven;
    if (mode == QLatin1String("ivtc")) // finds the whole picture of a film again
        return first;

    QImage result = woven;
    for (int y = 0; y < size.height(); ++y)
    {
        auto *line = reinterpret_cast<QRgb *>(result.scanLine(y));
        const auto pixel = [&woven](int x, int row) { return woven.pixel(x, std::clamp(row, 0, woven.height() - 2)); };
        const int even = y & ~1;
        for (int x = 0; x < size.width(); ++x)
        {
            if (mode == QLatin1String("discard") || mode == QLatin1String("bob"))
                line[x] = pixel(x, even);
            else if (mode == QLatin1String("mean"))
                line[x] = blend(pixel(x, even), woven.pixel(x, even + 1), .5);
            else if (mode == QLatin1String("blend"))
                line[x] = blend(pixel(x, y - 1), woven.pixel(x, y), .5);
            else if (y & 1)
            {
                const QRgb between = blend(pixel(x, y - 1), pixel(x, y + 1), .5);
                if (mode == QLatin1String("phosphor"))
                    line[x] = blend(woven.pixel(x, y), qRgb(0, 0, 0), .35);
                // X and Yadif keep the lines of what stands still.
                else if (mode == QLatin1String("linear") || std::abs(qGray(between) - qGray(line[x])) > 12)
                    line[x] = between;
            }
        }
    }
    return result;
}

// Compressed too much: every block of 16x16 has a colour of its own.
QImage blocks(qreal amount)
{
    const QSize size(320, 180);
    QImage image = film(0, size);
    for (int top = 0; top < size.height(); top += 16)
        for (int left = 0; left < size.width(); left += 16)
        {
            const QRect block = QRect(left, top, 16, 16) & image.rect();
            const QRgb middle = image.pixel(block.center());
            const int light = (left / 16 * 7 + top / 16 * 11) % 5 * 5 - 10;
            const QRgb flat = qRgb(std::clamp(qRed(middle) + light, 0, 255), std::clamp(qGreen(middle) + light, 0, 255),
                                   std::clamp(qBlue(middle) + light, 0, 255));
            for (int y = block.top(); y <= block.bottom(); ++y)
                for (int x = block.left(); x <= block.right(); ++x)
                    image.setPixel(x, y, blend(image.pixel(x, y), flat, amount * .6));
        }
    return image;
}

void drawPicture(Scene &s, P picture, const QVariant &value)
{
    const bool on = value.toBool();
    switch (picture)
    {
    case P::Fullscreen:
        if (on)
        {
            s.player(Scene::full());
            break;
        }
        s.desktop();
        s.player({52, 24, 216, 121});
        break;
    case P::Decorations:
        s.desktop();
        if (on)
        {
            s.box({48, 14, 224, 140}, QColor(0xf3f3f3), 5, QColor(0x808080));
            s.line({58, 23}, {120, 23}, QColor(0x404040), 4);
            for (int i = 0; i < 3; ++i)
                s.box({256. - 16 * i, 19, 8, 8}, Qt::transparent, 0, QColor(0x404040), 1.5);
        }
        s.film({52, 32, 216, 118});
        break;
    case P::Deinterlace:
    case P::DeinterlaceMode:
    {
        const QString mode = picture == P::DeinterlaceMode ? value.toString()
                           : value.toInt() ? QStringLiteral("x") : QString();
        s.p.setRenderHint(QPainter::SmoothPixmapTransform, false);
        s.p.drawImage(Scene::full(), fields(mode == QLatin1String("auto") ? QStringLiteral("x") : mode));
        break;
    }
    case P::AspectRatio:
    {
        s.p.fillRect(Scene::full(), Qt::black);
        const QStringList parts = value.toString().split(QLatin1Char(':'));
        const double w = parts.value(0).toDouble(), h = parts.size() > 1 ? parts.at(1).toDouble() : 1;
        const QSizeF shape = QSizeF(w > 0 && h > 0 ? w / h : 16 / 9., 1).scaled(Scene::full().size(), Qt::KeepAspectRatio);
        const QRectF r(Scene::full().center() - QPointF(shape.width() / 2, shape.height() / 2), shape);
        s.film(r);
        // A circle shows the stretching.
        s.p.setBrush(Qt::NoBrush);
        s.p.setPen(QPen(s.ink, 4));
        s.p.drawEllipse(r.center(), 46 * r.width() / Scene::W, 46 * r.height() / Scene::H);
        break;
    }
    case P::PostProcessing:
        s.p.drawImage(Scene::full(), blocks(1 - value.toInt() / 6.));
        break;
    default: // LoopFilter
        s.p.drawImage(Scene::full(), blocks(value.toInt() / 4.));
        break;
    }
}

void drawSnapshot(Scene &s, P picture, const QVariant &value, PictureContext::Snapshot file)
{
    if (picture == P::SnapshotFolder)
        file.folder = value.toString();
    else if (picture == P::SnapshotPrefix)
        file.prefix = value.toString();
    else if (picture == P::SnapshotNumbers)
        file.numbers = value.toBool();
    else
        file.format = value.toString();
    if (file.folder.isEmpty())
        file.folder = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);

    s.backdrop();
    s.folder({18, 12, 34, 26});
    const auto text = [&s](const QRectF &r, const QString &string, const QColor &color, int size, Qt::TextElideMode cut) {
        QFont font = QGuiApplication::font();
        font.setPixelSize(size);
        font.setBold(true);
        s.p.setFont(font);
        s.p.setPen(color);
        s.p.drawText(r, Qt::AlignLeft | Qt::AlignVCenter, QFontMetricsF(font).elidedText(string, cut, r.width()));
    };
    text({62, 12, 246, 28}, QDir::toNativeSeparators(file.folder), s.text, 14, Qt::ElideMiddle);
    s.line({34, 44}, {34, 92}, s.soft, 2);
    s.line({34, 92}, {56, 92}, s.soft, 2);
    s.film({62, 50, 150, 84}, 0, 4);
    // Set apart, because the whole name does not always fit.
    s.box({222, 78, 82, 28}, s.accent, 6);
    s.label({222, 78, 82, 28}, file.format.toUpper(), s.accentInk, 15);
    const QString number = file.numbers ? QStringLiteral("00001") : QStringLiteral("2026-03-14-15h09m26s535");
    text({12, 144, 300, 26}, file.prefix + number + QLatin1Char('.') + file.format, s.text, 14, Qt::ElideMiddle);
}

// Same rules as SpuRenderRegion() for two subtitles shown at once.
void drawSecondSubtitles(Scene &s, P picture, const QVariant &value, const PictureContext &context)
{
    const int place = picture == P::SecondSubtitlesPlace ? value.toInt() : context.secondPlace;
    const int offset = picture == P::SecondSubtitlesOffset ? value.toInt() : context.secondOffset;
    s.film(Scene::full());
    const auto cue = [&s](const QRectF &r, const QColor &color) {
        s.box(r, QColor(0, 0, 0, 170), 3);
        s.line({r.x() + 8, r.center().y()}, {r.right() - 8, r.center().y()}, color, 6);
    };
    const QRectF first(90, 154, 140, 16);
    QRectF second(100, 154, 120, 16);
    if (place >= 0)
    {
        second.moveLeft(place & 1 ? 10 : place & 2 ? 190 : 100);
        second.moveTop(place & 4 ? 10 : place & 8 ? 154 : 82);
    }
    second.translate(0, -offset / 6.);
    if (second.intersects(first))
        second.moveBottom(first.top() - 2);
    second.moveTop(std::clamp(second.top(), 2., Scene::H - 18));
    cue(first, s.ink);
    cue(second, s.warm);
}

void drawWheel(Scene &s, bool sideways, int mode)
{
    s.backdrop();
    s.box({22, 28, 78, 124}, s.base, 39, s.text, 3);
    s.line({61, 30}, {61, 50}, s.text, 2);
    s.box({52, 50, 18, 34}, s.accent, 9);
    if (sideways)
    {
        s.arrow({78, 67}, {118, 67}, s.accent, 4);
        s.arrow({44, 67}, {4, 67}, s.soft, 4);
    }
    else
    {
        s.arrow({61, 44}, {61, 6}, s.accent, 4);
        s.arrow({61, 90}, {61, 126}, s.soft, 4);
    }

    const QRectF r(136, 40, 170, 96);
    s.film(r, 0, 4);
    if (mode < 0)
        return;
    if (mode == 0)
    {
        s.box({144, 66, 154, 44}, QColor(0, 0, 0, 190), 8);
        s.shape({{156, 83}, {162, 83}, {170, 76}, {170, 100}, {162, 93}, {156, 93}}, s.ink);
        s.line({182, 88}, {286, 88}, QColor(255, 255, 255, 90), 6);
        s.line({182, 88}, {232, 88}, s.ink, 6);
        s.arrow({236, 88}, {272, 88}, s.accent, 5);
        return;
    }
    const bool forward = mode == 2;
    s.box({140, 104, 162, 28}, QColor(0, 0, 0, 190), 6);
    s.timeline(152, 118, 138, .5);
    s.arrow({221, 118}, {forward ? 262. : 180., 118}, s.accent, 5);
}

}

void drawMedia(Scene &scene, SettingPicture picture, const QVariant &value, const PictureContext &context)
{
    switch (picture)
    {
    case P::KeepPitch: case P::Normalize: case P::NormalizeLevel: case P::ReplayGain:
        drawSound(scene, picture, value, context);
        break;
    case P::SnapshotFolder: case P::SnapshotPrefix: case P::SnapshotNumbers: case P::SnapshotFormat:
        drawSnapshot(scene, picture, value, context.snapshot);
        break;
    case P::SecondSubtitlesPlace: case P::SecondSubtitlesOffset:
        drawSecondSubtitles(scene, picture, value, context);
        break;
    case P::WheelVertical: case P::WheelHorizontal:
        drawWheel(scene, picture == P::WheelHorizontal, value.toInt());
        break;
    default:
        drawPicture(scene, picture, value);
        break;
    }
}

}
