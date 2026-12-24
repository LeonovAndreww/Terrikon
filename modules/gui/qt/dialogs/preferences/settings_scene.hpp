// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef VLC_QT_SETTINGS_SCENE_HPP
#define VLC_QT_SETTINGS_SCENE_HPP

#include <QGuiApplication>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>

#include <cmath>

namespace prefs
{

// What the drawn library window looks like.
struct WindowLook
{
    bool titleBar = false, menuBar = false, tiles = true;
    QColor side, area; // invalid: the colours of the palette
};

// A small vocabulary of shapes for the pictures of settings, on a canvas of
// 320x180. Pictures carry no words, so they need no translation.
class Scene
{
public:
    static constexpr qreal W = 320, H = 180;
    static QRectF full() { return {0, 0, W, H}; }

    Scene(QPainter &painter, const QPalette &colors)
        : p(painter), window(colors.color(QPalette::Window)), base(colors.color(QPalette::Base)),
          text(colors.color(QPalette::WindowText)), accent(colors.color(QPalette::Highlight)),
          accentInk(colors.color(QPalette::HighlightedText)), faint(mix(window, text, .22)),
          soft(mix(window, text, .5))
    {
        // An accent close to the background would hide the point of a picture.
        if (std::abs(accent.lightness() - window.lightness()) < 40)
        {
            accent = text;
            accentInk = window;
        }
    }

    static QColor mix(const QColor &a, const QColor &b, float share)
    {
        return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * share,
                                a.greenF() + (b.greenF() - a.greenF()) * share,
                                a.blueF() + (b.blueF() - a.blueF()) * share);
    }

    QPainter &p;
    QColor window, base, text, accent, accentInk, faint, soft;
    // Player panels are dark in every colour scheme.
    const QColor panel{0x17, 0x17, 0x17};
    const QColor ink{Qt::white};
    const QColor warm{0xff, 0xb8, 0x4d};

    void backdrop() { p.fillRect(full(), window); }
    void box(const QRectF &r, const QColor &fill, qreal radius = 0, const QColor &outline = Qt::transparent,
             qreal width = 1)
    {
        p.setPen(outline.alpha() ? QPen(outline, width) : QPen(Qt::NoPen));
        p.setBrush(fill);
        p.drawRoundedRect(r, radius, radius);
    }
    void line(QPointF a, QPointF b, const QColor &color, qreal width = 2)
    {
        p.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(a, b);
    }
    void shape(const QPolygonF &points, const QColor &fill)
    {
        p.setPen(QPen(fill, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(fill);
        p.drawPolygon(points);
    }
    void label(const QRectF &r, const QString &string, const QColor &color, int size,
               int align = Qt::AlignCenter)
    {
        QFont font = QGuiApplication::font();
        font.setPixelSize(size);
        font.setBold(true);
        p.setFont(font);
        p.setPen(color);
        p.drawText(r, align | Qt::TextDontClip, string);
    }

    // A made-up landscape; `shade` tells several videos apart.
    void film(const QRectF &r, int shade = 0, qreal radius = 0)
    {
        static const QColor skies[] {QColor(0x5d86b8), QColor(0xb77d5a), QColor(0x7a6ca8),
                                     QColor(0x4f9a92), QColor(0xa65f73)};
        p.save();
        QPainterPath clip;
        clip.addRoundedRect(r, radius, radius);
        p.setClipPath(clip, Qt::IntersectClip);
        const QColor top = skies[shade % 5];
        QLinearGradient sky(r.topLeft(), r.bottomLeft());
        sky.setColorAt(0, top);
        sky.setColorAt(1, top.lighter(165));
        p.fillRect(r, sky);
        p.translate(r.topLeft());
        p.scale(r.width() / W, r.height() / H);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0xffe8a8));
        p.drawEllipse(QPointF(236, 52), 22, 22);
        p.setBrush(top.darker(150));
        p.drawPolygon(QPolygonF{{-10, 150}, {82, 62}, {190, 150}});
        p.setBrush(top.darker(190));
        p.drawPolygon(QPolygonF{{100, 150}, {214, 88}, {340, 150}});
        p.setBrush(QColor(0x2f4a3a));
        p.drawRect(QRectF(-10, 146, 340, 40));
        p.restore();
    }

    void play(QPointF c, qreal s, const QColor &color)
    {
        shape({{c.x() - s * .6, c.y() - s}, {c.x() - s * .6, c.y() + s}, {c.x() + s, c.y()}}, color);
    }
    void pause(QPointF c, qreal s, const QColor &color)
    {
        box({c.x() - s * .8, c.y() - s, s * .55, 2 * s}, color, 1);
        box({c.x() + s * .25, c.y() - s, s * .55, 2 * s}, color, 1);
    }
    void next(QPointF c, qreal s, const QColor &color, bool back = false)
    {
        const qreal d = back ? -s : s;
        shape({{c.x() - d * .7, c.y() - s}, {c.x() - d * .7, c.y() + s}, {c.x() + d * .6, c.y()}}, color);
        line({c.x() + d * .9, c.y() - s}, {c.x() + d * .9, c.y() + s}, color, 2.5);
    }
    void note(QPointF c, qreal s, const QColor &color)
    {
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawEllipse(QPointF(c.x() - s * .5, c.y() + s * .7), s * .42, s * .32);
        p.drawEllipse(QPointF(c.x() + s * .6, c.y() + s * .5), s * .42, s * .32);
        line({c.x() - s * .15, c.y() + s * .7}, {c.x() - s * .15, c.y() - s * .8}, color, s * .16);
        line({c.x() + s * .95, c.y() + s * .5}, {c.x() + s * .95, c.y() - s}, color, s * .16);
        line({c.x() - s * .15, c.y() - s * .8}, {c.x() + s * .95, c.y() - s}, color, s * .3);
    }
    void check(QPointF c, qreal s, const QColor &color)
    {
        line(c + QPointF(-s, 0), c + QPointF(-s * .3, s * .7), color, s * .4);
        line(c + QPointF(-s * .3, s * .7), c + QPointF(s, -s * .7), color, s * .4);
    }
    void cross(QPointF c, qreal s)
    {
        const QColor red(0xd1, 0x34, 0x38);
        line(c - QPointF(s, s), c + QPointF(s, s), red, s * .5);
        line(c + QPointF(-s, s), c + QPointF(s, -s), red, s * .5);
    }
    void arrow(QPointF from, QPointF to, const QColor &color, qreal width = 4)
    {
        const QPointF u = (to - from) / QLineF(from, to).length(), n(-u.y(), u.x());
        line(from, to - u * width * 2, color, width);
        shape({to, to - u * width * 3 + n * width * 1.8, to - u * width * 3 - n * width * 1.8}, color);
    }
    // A dark round sign over a video.
    void sign(QPointF c, qreal radius)
    {
        box({c.x() - radius, c.y() - radius, 2 * radius, 2 * radius}, QColor(0, 0, 0, 190), radius);
    }

    void pointer(QPointF at, qreal s = 1)
    {
        p.save();
        p.translate(at);
        p.scale(s, s);
        p.setPen(QPen(Qt::black, 1.5));
        p.setBrush(Qt::white);
        p.drawPolygon(QPolygonF{{0, 0}, {0, 19}, {4.6, 14.8}, {8, 22}, {11.4, 20.4}, {8, 13.4}, {14, 13}});
        p.restore();
    }
    void hand(QPointF at, qreal s = 1)
    {
        p.save();
        p.translate(at);
        p.scale(s, s);
        QPainterPath path;
        path.setFillRule(Qt::WindingFill);
        path.addRoundedRect(QRectF(-2.5, 0, 5, 18), 2.5, 2.5);
        path.addRoundedRect(QRectF(2, 8, 5, 12), 2.5, 2.5);
        path.addRoundedRect(QRectF(6.5, 9, 5, 12), 2.5, 2.5);
        path.addRoundedRect(QRectF(-2.5, 13, 14, 13), 4, 4);
        path.addRoundedRect(QRectF(-7.5, 12, 6, 9), 2.5, 2.5);
        p.setPen(QPen(Qt::black, 1.5));
        p.setBrush(Qt::white);
        p.drawPath(path.simplified());
        p.restore();
    }

    void timeline(qreal x, qreal y, qreal width, qreal share, const QColor &track = QColor(255, 255, 255, 90))
    {
        line({x, y}, {x + width, y}, track, 4);
        line({x, y}, {x + width * share, y}, ink, 4);
        p.setPen(Qt::NoPen);
        p.setBrush(ink);
        p.drawEllipse(QPointF(x + width * share, y), 5, 5);
    }
    // A playing video with its controls.
    void player(const QRectF &r, qreal share = .45, int shade = 0)
    {
        film(r, shade);
        p.save();
        p.translate(r.topLeft());
        p.scale(r.width() / W, r.height() / H);
        box({10, 138, 300, 34}, QColor(23, 23, 23, 225), 8);
        timeline(22, 146, 276, share);
        pause({160, 160}, 6, ink);
        next({136, 160}, 4.5, ink, true);
        next({184, 160}, 4.5, ink);
        p.restore();
    }

    void tiles(const QRectF &r, int count, int shade = 0)
    {
        constexpr int columns = 3;
        constexpr qreal gap = 6;
        const qreal w = (r.width() - gap * (columns - 1)) / columns, h = w * .56;
        for (int i = 0; i < count; ++i)
        {
            const QRectF tile(r.x() + (i % columns) * (w + gap), r.y() + (i / columns) * (h + 16), w, h);
            film(tile, i + shade, 4);
            line({tile.x() + 2, tile.bottom() + 6}, {tile.x() + w * .65, tile.bottom() + 6}, soft, 3);
        }
    }
    // The library window. Returns its main area.
    QRectF library(const QRectF &r, const WindowLook &look = {})
    {
        QPainterPath clip;
        clip.addRoundedRect(r, 5, 5);
        p.save();
        p.setClipPath(clip, Qt::IntersectClip);
        const qreal unit = r.width() / 260;
        qreal y = r.y();
        if (look.titleBar)
        {
            box({r.x(), y, r.width(), 18 * unit}, accent);
            line({r.x() + 8 * unit, y + 9 * unit}, {r.x() + 60 * unit, y + 9 * unit}, accentInk, 4 * unit);
            for (int i = 0; i < 3; ++i)
                box({r.right() - (16 + 15 * i) * unit, y + 5 * unit, 8 * unit, 8 * unit}, Qt::transparent, 0,
                    accentInk, 1.5);
            y += 18 * unit;
        }
        if (look.menuBar)
        {
            box({r.x(), y, r.width(), 16 * unit}, faint);
            for (int i = 0; i < 6; ++i)
                line({r.x() + (9 + 28 * i) * unit, y + 8 * unit},
                     {r.x() + (26 + 28 * i) * unit, y + 8 * unit}, text, 4 * unit);
            y += 16 * unit;
        }
        const qreal sideWidth = 58 * unit;
        p.fillRect(QRectF(r.x(), y, sideWidth, r.bottom() - y), look.side.isValid() ? look.side : window);
        const QRectF main(r.x() + sideWidth, y, r.width() - sideWidth, r.bottom() - y);
        p.fillRect(main, look.area.isValid() ? look.area : base);
        for (int i = 0; i < 5; ++i)
            line({r.x() + 10 * unit, y + (14 + 16 * i) * unit},
                 {r.x() + (i ? 42 : 48) * unit, y + (14 + 16 * i) * unit}, i ? soft : accent, 4 * unit);
        if (!look.titleBar)
            for (int i = 0; i < 3; ++i)
                line({r.right() - (13 + 12 * i) * unit, y + 6 * unit},
                     {r.right() - (7 + 12 * i) * unit, y + 6 * unit}, soft, 2.5 * unit);
        if (look.tiles)
            tiles(main.adjusted(8 * unit, 14 * unit, -6 * unit, 0), 9);
        p.restore();
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(soft, 1));
        p.drawPath(clip);
        return main;
    }

    void desktop(bool bar = true)
    {
        QLinearGradient sky(0, 0, W, H);
        sky.setColorAt(0, QColor(0x3b6ea5));
        sky.setColorAt(1, QColor(0x8bb8c9));
        p.fillRect(full(), sky);
        static const QColor blobs[] {QColor(0xe0a458), QColor(0xd96c75), QColor(0x6a4c93),
                                     QColor(0xf4e285), QColor(0x5b8e7d), QColor(0xf7f7f7)};
        for (int i = 0; i < 6; ++i)
        {
            p.save();
            p.translate(18 + i * 56, 26 + (i % 2) * 46);
            p.rotate(18);
            box({0, 0, 34, 74}, blobs[i], 6);
            p.restore();
        }
        if (bar)
            taskbar();
    }
    void taskbar()
    {
        p.fillRect(QRectF(0, H - 20, W, 20), QColor(0x202020));
        box({8, H - 16, 12, 12}, QColor(0x7f7f7f), 2);
        box({28, H - 16, 30, 12}, QColor(0xff8800), 2);
        label({W - 44, H - 20, 38, 20}, QStringLiteral("12:30"), ink, 11);
    }
    // The window of another program.
    void otherWindow(const QRectF &r)
    {
        box(r, QColor(0xfafafa), 4, QColor(0x808080));
        box({r.x(), r.y(), r.width(), 13}, QColor(0xc9ced6), 3);
        for (int i = 0; i < int((r.height() - 24) / 12); ++i)
            line({r.x() + 10, r.y() + 24 + 12 * i}, {r.right() - (i % 3 ? 14 : 44), r.y() + 24 + 12 * i},
                 QColor(0xa0a5ad), 3);
    }

    void queue(const QRectF &r, int count, int current, int added = -1)
    {
        box(r, base, 6, soft);
        for (int i = 0; i < count; ++i)
        {
            const QRectF row(r.x() + 5, r.y() + 6 + 23 * i, r.width() - 10, 20);
            if (i == current)
                box(row, faint, 3);
            film({row.x() + 3, row.y() + 3, 24, 14}, i, 2);
            line({row.x() + 34, row.center().y()}, {row.right() - (i % 2 ? 26 : 14), row.center().y()},
                 i == added ? accent : text, 3);
            if (i == current)
                play({row.x() + 15, row.center().y()}, 4, ink);
            if (i == added)
                box(row, Qt::transparent, 3, accent, 2);
        }
    }
    void folder(const QRectF &r)
    {
        box({r.x(), r.y(), r.width() * .45, r.height() * .3}, QColor(0xd99a2b), 3);
        box({r.x(), r.y() + r.height() * .14, r.width(), r.height() * .86}, QColor(0xf4bd4f), 4);
    }
    void document(const QRectF &r, bool lines)
    {
        box(r, base, 4, text, 1.5);
        for (int i = 0; lines && i < int((r.height() - 14) / 11); ++i)
            line({r.x() + 10, r.y() + 14 + 11 * i}, {r.right() - (i % 3 == 1 ? 26 : 10), r.y() + 14 + 11 * i},
                 i % 4 == 2 ? accent : soft, 3);
    }
    void cloud(QPointF c, qreal s, const QColor &color)
    {
        QPainterPath path;
        path.setFillRule(Qt::WindingFill);
        path.addEllipse(c + QPointF(-s * .8, s * .1), s * .55, s * .5);
        path.addEllipse(c + QPointF(0, -s * .2), s * .75, s * .75);
        path.addEllipse(c + QPointF(s * .85, s * .15), s * .5, s * .45);
        path.addRect(QRectF(c.x() - s * .8, c.y() + s * .1, s * 1.65, s * .5));
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawPath(path);
    }
};

}

#endif
