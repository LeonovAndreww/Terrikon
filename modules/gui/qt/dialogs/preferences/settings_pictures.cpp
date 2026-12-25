// SPDX-License-Identifier: GPL-2.0-or-later
#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "settings_pictures.hpp"

#include "qt.hpp"
#include "settings_scene.hpp"
#include "style/surface_style.hpp"
#include "surface_style_editor.hpp"
#include "terrikon/settings_preview.hpp"

#include <QLocale>
#include <QStyleHints>

#include <algorithm>
#include <cmath>

namespace prefs
{
namespace
{

using P = SettingPicture;

QPalette schemePalette(bool dark)
{
    QPalette palette;
    const auto set = [&palette](QPalette::ColorRole role, QRgb color) { palette.setColor(role, QColor(color)); };
    set(QPalette::Window, dark ? 0x1b1b1b : 0xf3f3f3);
    set(QPalette::Base, dark ? 0x101010 : 0xffffff);
    set(QPalette::WindowText, dark ? 0xffffff : 0x1a1a1a);
    set(QPalette::Text, dark ? 0xffffff : 0x1a1a1a);
    set(QPalette::Button, dark ? 0x333333 : 0xdedede);
    set(QPalette::ButtonText, dark ? 0xffffff : 0x1a1a1a);
    set(QPalette::Highlight, dark ? 0xededed : 0x1f1f1f);
    set(QPalette::HighlightedText, dark ? 0x1a1a1a : 0xffffff);
    return palette;
}

// Same choices as SystemPalette::refreshAccentColors().
QColor accentFill(const QString &accent, const PictureContext &context)
{
    const auto &palette = context.palette;
    const bool dark = palette.color(QPalette::Window).lightness()
                    < palette.color(QPalette::WindowText).lightness();
    if (accent == QLatin1String("mono"))
        return QColor(dark ? 0xededed : 0x1f1f1f);
    if (accent == QLatin1String("default"))
        return QColor(dark ? 0xff8800 : 0xff610a);
    if (accent == QLatin1String("system"))
        return qGuiApp->palette().color(QPalette::Accent);
    return context.customAccent;
}

// The looks of WaveformView, on fixed peaks.
void wave(Scene &s, const QRectF &r, const QString &look)
{
    const auto level = [](qreal x) {
        return .18 + .82 * std::abs(std::sin(x * 9.4) * std::cos(x * 23 + 1) * (.55 + .45 * std::sin(x * 3.1)));
    };
    if (look == QLatin1String("bars"))
    {
        for (int i = 0; i < int(r.width() / 5); ++i)
        {
            const qreal h = level(i * 5 / r.width()) * r.height();
            s.box({r.x() + i * 5, r.bottom() - h, 2.6, h}, s.ink, 1.3);
        }
        return;
    }
    // One side of an envelope: from the line `y`, `height` up or down.
    const auto side = [&](qreal y, qreal height, qreal phase) {
        QPolygonF edge;
        for (int i = 0; i <= 90; ++i)
            edge << QPointF(r.x() + r.width() * i / 90, y - level(i / 90. + phase) * height);
        QPolygonF area = edge;
        area << QPointF(r.right(), y) << QPointF(r.x(), y);
        s.p.setPen(Qt::NoPen);
        s.p.setBrush(QColor(255, 255, 255, 100));
        s.p.drawPolygon(area);
        s.p.setPen(QPen(s.ink, 1.6));
        s.p.drawPolyline(edge);
    };
    if (look == QLatin1String("curve"))
        side(r.bottom(), r.height(), 0);
    else if (look == QLatin1String("mirror"))
    {
        side(r.center().y(), r.height() / 2, 0);
        side(r.center().y(), -r.height() / 2, 0);
    }
    else if (look == QLatin1String("split"))
    {
        side(r.center().y() - 5, r.height() / 2 - 5, 0);
        side(r.center().y() + 5, 5 - r.height() / 2, .3);
    }
}

// The library over the desktop, with see-through parts in percent.
void glassWindow(Scene &s, int side, int area, int kind, int blur, qreal scale)
{
    s.desktop(false);
    const QRectF r(28, 18, 264, 146);
    QImage behind = static_cast<const QImage *>(s.p.device())->copy();
    if (kind != 2 && blur > 0)
    {
        const QSize small = behind.size() / (1 + blur * scale / 5);
        behind = behind.scaled(small.expandedTo({2, 2}), Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                       .scaled(behind.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    QPainterPath clip;
    clip.addRoundedRect(r, 5, 5);
    s.p.save();
    s.p.setClipPath(clip, Qt::IntersectClip);
    s.p.drawImage(Scene::full(), behind);
    if (kind == 0) // acrylic: richer colours
    {
        s.p.setCompositionMode(QPainter::CompositionMode_Overlay);
        s.p.drawImage(Scene::full(), behind);
    }
    s.p.restore();
    const auto seeThrough = [](QColor color, int percent) {
        color.setAlphaF(1 - percent / 100.f);
        return color;
    };
    WindowLook look;
    look.side = seeThrough(s.window, side);
    look.area = seeThrough(s.base, area);
    s.library(r, look);
}

void drawWindow(Scene &s, P picture, const QVariant &value, qreal scale)
{
    const bool on = value.toBool();
    const int number = value.toInt();
    const QRectF win(30, 14, 260, 152);
    switch (picture)
    {
    case P::Language:
    {
        s.backdrop();
        s.box({40, 22, 240, 136}, s.base, 6, s.soft);
        const QString code = value.toString();
        const QLocale locale = code == QLatin1String("auto") ? QLocale::system() : QLocale(code);
        const QString word = locale.nativeLanguageName();
        s.label({40, 40, 240, 60}, word.isEmpty() ? code : word, s.text, word.size() > 12 ? 20 : 28);
        for (int i = 0; i < 3; ++i)
            s.box({70. + 62 * i, 118, 54, 20}, i ? s.faint : s.accent, 4);
        break;
    }
    case P::Accent: // selected tab, slider, switch and button
        s.backdrop();
        s.box({40, 16, 240, 148}, s.base, 6, s.soft);
        for (int i = 0; i < 3; ++i)
            s.line({60. + 72 * i, 38}, {104. + 72 * i, 38}, i ? s.soft : s.text, 5);
        s.line({60, 50}, {104, 50}, s.accent, 4);
        s.line({60, 82}, {260, 82}, s.faint, 6);
        s.line({60, 82}, {182, 82}, s.accent, 6);
        s.box({174, 74, 16, 16}, s.accent, 8);
        s.box({60, 114, 54, 28}, s.accent, 14);
        s.box({89, 117, 22, 22}, s.accentInk, 11);
        s.box({142, 112, 118, 32}, s.accent, 5);
        s.line({170, 128}, {232, 128}, s.accentInk, 5);
        break;
    case P::Layout:
    {
        s.backdrop();
        WindowLook look;
        look.titleBar = look.menuBar = number == 1;
        s.library(win, look);
        if (number == 1)
        {
            s.box({30, 142, 260, 24}, s.faint);
            s.line({44, 154}, {250, 154}, s.soft, 4);
            s.play({268, 154}, 6, s.text);
        }
        break;
    }
    case P::Skin:
        s.backdrop();
        if (value.toString().isEmpty())
        {
            s.library(win);
            break;
        }
        s.box({44, 50, 232, 80}, QColor(0x5b3c88), 40, QColor(0xd9c6ff), 3);
        s.box({120, 66, 110, 26}, QColor(0x1d3b2a), 4);
        s.label({120, 66, 110, 26}, QStringLiteral("03:14"), QColor(0x7dffb0), 18);
        s.play({88, 90}, 16, QColor(0xffd166));
        s.timeline(120, 110, 110, .5);
        break;
    case P::MinimalView:
        s.backdrop();
        s.film(win, 0, 5);
        if (!on)
        {
            s.box({30, 14, 260, 18}, s.panel, 4);
            s.line({40, 23}, {110, 23}, s.ink, 3);
            s.box({30, 134, 260, 32}, s.panel, 4);
            s.timeline(42, 142, 236, .4);
            s.pause({160, 155}, 5, s.ink);
        }
        break;
    case P::TitleBar:
    case P::MenuBar:
    {
        s.backdrop();
        WindowLook look;
        (picture == P::TitleBar ? look.titleBar : look.menuBar) = on;
        s.library(win, look);
        break;
    }
    case P::PinControls:
        if (on)
        {
            s.p.fillRect(Scene::full(), Qt::black);
            s.film({44, 4, 232, 130});
            s.box({0, 140, 320, 40}, s.panel, 0, QColor(255, 255, 255, 50));
            s.timeline(14, 148, 292, .45);
            s.pause({160, 165}, 6, s.ink);
        }
        else
            s.player(Scene::full());
        break;
    case P::EmbedVideo:
        s.desktop();
        if (on)
            s.player({50, 14, 220, 124}, .4);
        else
        {
            s.library({14, 12, 186, 112});
            s.box({150, 46, 156, 14}, QColor(0xc9ced6));
            s.film({150, 60, 156, 88});
        }
        break;
    case P::ResizeToVideo:
    {
        s.desktop();
        const QRectF r = on ? QRectF(40, 28, 240, 108) : QRectF(92, 18, 136, 134);
        const qreal h = r.width() * .45;
        s.box(r.adjusted(-3, -14, 3, 3), QColor(0xc9ced6), 3);
        s.p.fillRect(r, Qt::black);
        s.film({r.x(), r.center().y() - h / 2, r.width(), h});
        break;
    }
    case P::TrayIcon:
        s.desktop(false);
        s.p.fillRect(QRectF(0, 104, Scene::W, 76), QColor(0x202020));
        s.label({218, 104, 94, 76}, QStringLiteral("12:30"), s.ink, 28);
        s.box({184, 131, 22, 22}, QColor(0x7f7f7f), 4);
        s.box({152, 131, 22, 22}, QColor(0x7f7f7f), 4);
        if (on)
        {
            s.box({100, 122, 40, 40}, QColor(0xff8800), 8);
            s.play({118, 142}, 10, s.ink);
        }
        break;
    case P::Notification:
        s.desktop();
        if (number == 2) // always: also beside the open window
            s.library({18, 20, 160, 112});
        if (number)
        {
            s.box({180, 98, 134, 54}, s.panel, 6, QColor(255, 255, 255, 110));
            s.film({187, 105, 40, 40}, 1, 3);
            s.line({238, 117}, {302, 117}, s.ink, 5);
            s.line({238, 133}, {282, 133}, QColor(255, 255, 255, 140), 4);
        }
        break;
    case P::AutoRaise:
    {
        s.desktop();
        const QRectF mine(76, 36, 210, 114), other(22, 14, 200, 118);
        if (number)
            s.otherWindow(other);
        s.player(mine, .1, number == 2 ? 2 : 0);
        if (number > 1) // music, or both
            s.note({number == 3 ? 226. : 180., 74}, 16, s.ink);
        if (!number)
            s.otherWindow(other);
        break;
    }
    case P::WidgetStyle:
    {
        const QString style = value.toString();
        const bool round = style.contains(QLatin1String("11"));
        const bool flat = style.contains(QLatin1String("fusion"), Qt::CaseInsensitive);
        const qreal radius = round ? 8 : flat ? 3 : 0, width = flat ? 1.5 : 1;
        s.backdrop();
        s.box({46, 20, 228, 140}, s.base, 4, s.soft);
        s.box({62, 36, 18, 18}, s.accent, round ? 5 : radius);
        s.check({71, 45}, 5, s.accentInk);
        s.line({92, 45}, {196, 45}, s.text, 4);
        s.box({62, 68, 196, 26}, flat ? s.window : s.base, radius, s.soft, width);
        s.line({74, 81}, {140, 81}, s.text, 4);
        s.shape({{238, 78}, {250, 78}, {244, 86}}, s.text);
        s.box({62, 116, 90, 28}, s.accent, radius);
        s.line({86, 130}, {128, 130}, s.accentInk, 4);
        s.box({168, 116, 90, 28}, s.faint, radius, s.soft, width);
        s.line({192, 130}, {234, 130}, s.text, 4);
        break;
    }
    case P::PauseMinimized:
        s.desktop();
        s.arrow({43, 92}, {43, 154}, s.ink, 6);
        s.sign({160, 76}, 42);
        if (on)
            s.pause({160, 76}, 18, s.ink);
        else
            s.play({156, 76}, 18, s.ink);
        break;
    case P::WindowTransparency: glassWindow(s, number, 0, 0, 16, scale); break;
    case P::ContentTransparency: glassWindow(s, 55, number, 0, 16, scale); break;
    case P::BlurKind: glassWindow(s, 80, 60, number, 16, scale); break;
    case P::BlurAmount: glassWindow(s, 80, 60, 1, number, scale); break;
    case P::Unfocused:
        glassWindow(s, on ? 75 : 0, on ? 30 : 0, 0, 16, scale);
        s.otherWindow({186, 62, 126, 98});
        break;
    case P::LeaveToPip:
        s.backdrop();
        s.library({14, 10, 292, 160});
        if (on)
        {
            s.player({176, 86, 122, 69});
            s.box({176, 86, 122, 69}, Qt::transparent, 2, s.accent, 2.5);
        }
        break;
    case P::RoundedPip:
        s.desktop(false);
        s.film({70, 32, 206, 116}, 0, on ? 22 : 0);
        s.box({70, 32, 206, 116}, Qt::transparent, on ? 22 : 0, QColor(0, 0, 0, 130), 1.5);
        break;
    case P::MinimizeVideo:
    case P::MinimizeMusic:
        s.desktop(false);
        s.otherWindow({14, 10, 200, 138});
        s.taskbar();
        if (on && picture == P::MinimizeVideo)
            s.player({166, 74, 144, 81});
        else if (on)
        {
            s.box({178, 90, 132, 64}, s.panel, 8, QColor(255, 255, 255, 110));
            s.film({185, 97, 50, 50}, 4, 5);
            s.line({246, 110}, {298, 110}, s.ink, 5);
            s.next({252, 134}, 5, s.ink, true);
            s.pause({272, 134}, 7, s.ink);
            s.next({292, 134}, 5, s.ink);
        }
        break;
    case P::HandCursor:
        s.backdrop();
        s.box({70, 48, 180, 64}, s.accent, 10);
        s.line({104, 80}, {216, 80}, s.accentInk, 7);
        if (on)
            s.hand({176, 80}, 2.4);
        else
            s.pointer({172, 80}, 2.6);
        break;
    case P::Journal:
        s.backdrop();
        s.library({14, 34, 168, 112});
        if (on)
        {
            s.arrow({188, 90}, {216, 90}, s.accent);
            s.document({224, 30, 82, 118}, true);
        }
        break;
    case P::Workaround:
        s.backdrop();
        s.box({60, 14, 200, 124}, s.base, 6, s.text, 3);
        s.line({160, 140}, {160, 156}, s.text, 8);
        s.line({120, 160}, {200, 160}, s.text, 6);
        if (on)
        {
            s.film({68, 22, 184, 108}, 0, 3);
            s.box({206, 92, 42, 42}, s.accent, 21);
            s.check({227, 113}, 12, s.accentInk);
        }
        else
        {
            for (int i = 0; i < 6; ++i) // a torn picture
            {
                s.p.save();
                s.p.setClipRect(QRectF(68, 22 + 18 * i, 184, 14), Qt::IntersectClip);
                s.film(QRectF(68 + (i % 2 ? 26 : -18), 22, 184, 108));
                s.p.restore();
            }
            s.box({206, 92, 42, 42}, QColor(0xc42b1c), 21);
            s.label({206, 92, 42, 42}, QStringLiteral("?"), s.ink, 26);
        }
        break;
    case P::PreviewPanel:
        s.backdrop();
        s.box({24, 12, 272, 156}, s.base, 5, s.soft);
        for (int i = 0; i < 7; ++i)
        {
            s.box({36, 24. + 20 * i, 12, 12}, i % 2 ? s.accent : s.base, 2, s.soft);
            s.line({58, 30. + 20 * i}, {(on ? 144. : 230.) - 18 * (i % 3), 30. + 20 * i}, s.text, 4);
        }
        if (on)
        {
            s.box({160, 18, 130, 144}, s.window, 4, s.accent, 2.5);
            s.film({170, 28, 110, 48}, 0, 3);
            s.film({170, 82, 110, 48}, 2, 3);
            s.line({170, 142}, {270, 142}, s.text, 4);
            s.line({170, 152}, {240, 152}, s.soft, 3);
        }
        break;
    default:
        break;
    }
}

void drawPlayer(Scene &s, P picture, const QVariant &value, const PictureContext &context)
{
    const bool on = value.toBool();
    const QRectF full = Scene::full();
    switch (picture)
    {
    case P::LastFrame:
        s.player(full, on ? 1 : .02, on ? 0 : 2);
        s.sign({160, 70}, 30);
        if (on)
            s.pause({160, 70}, 13, s.ink);
        else
            s.next({160, 70}, 13, s.ink);
        break;
    case P::ContinuePlayback:
    {
        const int number = value.toInt(); // never, ask, always
        s.player(full, number == 2 ? .6 : 0);
        if (number == 1)
        {
            s.box({64, 30, 192, 84}, s.panel, 8, QColor(255, 255, 255, 110));
            s.label({64, 34, 192, 40}, QStringLiteral("0:42 ?"), s.ink, 24);
            s.box({82, 80, 72, 22}, s.ink, 4);
            s.play({118, 91}, 7, s.panel);
            s.box({166, 80, 72, 22}, QColor(255, 255, 255, 60), 4);
            s.next({202, 91}, 6, s.ink, true);
        }
        else
        {
            const qreal x = number == 2 ? 187 : 22;
            s.sign({160, 66}, 30);
            s.play({157, 66}, 14, s.ink);
            s.box({std::max(10., x - 32), 106, 64, 24}, s.panel, 6);
            s.label({std::max(10., x - 32), 106, 64, 24},
                    number == 2 ? QStringLiteral("0:42") : QStringLiteral("0:00"), s.ink, 17);
        }
        break;
    }
    case P::HoldSpeed:
        s.player(full);
        if (on)
        {
            s.box({114, 10, 92, 34}, QColor(0, 0, 0, 200), 17);
            s.label({114, 10, 58, 34}, QStringLiteral("2×"), s.ink, 23);
            s.play({176, 27}, 7, s.ink);
            s.play({188, 27}, 7, s.ink);
            s.box({144, 62, 46, 46}, QColor(255, 255, 255, 110), 23, s.ink, 2);
        }
        s.pointer({166, 84}, 1.5);
        break;
    case P::EdgeSeek:
        s.player(full);
        if (on)
        {
            s.p.setPen(Qt::NoPen);
            s.p.setBrush(QColor(0, 0, 0, 130));
            s.p.drawEllipse(QPointF(340, 72), 124, 120);
            s.play({258, 42}, 10, s.ink);
            s.play({278, 42}, 10, s.ink);
            s.label({228, 56, 80, 30}, QStringLiteral("+10"), s.ink, 22);
        }
        s.pointer({284, 92}, 1.5);
        break;
    case P::EdgeButtons:
        s.player(full);
        for (int i = 0; on && i < 2; ++i)
        {
            const QPointF c(i ? 290 : 30, 76);
            s.sign(c, 22);
            s.next(c, 10, s.ink, !i);
        }
        break;
    case P::EndControls:
        s.player(full, on ? 1 : 0, on ? 0 : 2);
        s.sign({160, 70}, 30);
        if (on)
        {
            s.pause({160, 70}, 13, s.ink);
            s.box({240, 14, 62, 30}, s.accent, 15); // the switch of the queue
            s.box({275, 17, 24, 24}, s.ink, 12);
        }
        else
            s.box({149, 59, 22, 22}, s.ink, 2);
        break;
    case P::NextCard:
        s.player(full, .96);
        if (on)
        {
            s.box({164, 64, 146, 66}, s.panel, 8, QColor(255, 255, 255, 110));
            s.film({171, 72, 70, 50}, 2, 4);
            s.line({252, 84}, {300, 84}, s.ink, 5);
            s.line({252, 98}, {286, 98}, QColor(255, 255, 255, 140), 4);
            s.next({260, 115}, 6, s.ink);
        }
        break;
    case P::PlaybackHints:
        s.player(full);
        if (on)
        {
            s.sign({160, 70}, 32);
            s.pause({160, 70}, 15, s.ink);
        }
        break;
    case P::SeekHints:
        s.player(full, .7);
        s.arrow({112, 120}, {212, 120}, s.ink, 5);
        if (on)
        {
            s.box({104, 46, 112, 42}, QColor(0, 0, 0, 200), 21);
            s.label({104, 46, 112, 42}, QStringLiteral("+0:10"), s.ink, 24);
        }
        break;
    case P::ChapterSkip:
        s.player(full, .06);
        s.line({40, 146}, {90, 146}, s.warm, 5);
        if (on)
        {
            s.box({196, 90, 112, 38}, s.panel, 8, QColor(255, 255, 255, 140), 1.5);
            s.line({212, 109}, {264, 109}, s.ink, 6);
            s.next({286, 109}, 9, s.ink);
        }
        break;
    case P::VolumeCap:
        s.film(full);
        s.box({26, 48, 268, 86}, QColor(0, 0, 0, 210), 10);
        s.shape({{42, 86}, {51, 86}, {62, 75}, {62, 109}, {51, 98}, {42, 98}}, s.ink);
        s.line({80, 92}, {240, 92}, QColor(255, 255, 255, 70), 10);
        s.line({80, 92}, {on ? 208. : 240., 92}, on ? s.ink : s.warm, 10);
        s.line({208, 76}, {208, 108}, s.ink, 2);
        s.label({168, 108, 80, 20}, QStringLiteral("100%"), s.ink, 14);
        s.label({200, 50, 88, 24}, on ? QStringLiteral("100%") : QStringLiteral("125%"),
                on ? s.ink : s.warm, 19);
        break;
    case P::EscapeBack:
        s.backdrop();
        s.box({14, 66, 56, 46}, s.base, 7, s.text, 2);
        s.label({14, 66, 56, 46}, QStringLiteral("Esc"), s.text, 19);
        s.arrow({78, 89}, {106, 89}, s.accent);
        if (on)
            s.library({114, 32, 196, 116});
        else
            s.player({114, 34, 196, 110});
        break;
    case P::Lyrics:
        s.p.fillRect(full, QColor(0x191320));
        s.film({on ? 18. : 104., 24, 112, 112}, 4, 6);
        for (int i = 0; on && i < 6; ++i)
            s.line({152, 34. + 20 * i}, {292. - 22 * (i % 3), 34. + 20 * i},
                   i == 2 ? s.ink : QColor(255, 255, 255, 90), i == 2 ? 8 : 5);
        s.timeline(18, 160, 284, .4);
        break;
    case P::LastPosition:
        s.player(full, .12);
        if (on)
        {
            s.box({202, 138, 16, 16}, s.warm, 8, s.ink, 2);
            s.arrow({210, 98}, {210, 134}, s.warm, 6);
        }
        break;
    case P::Waveform:
    case P::SlowWaveforms:
    {
        const QString look = picture == P::Waveform ? value.toString()
                           : on ? QStringLiteral("curve") : QStringLiteral("off");
        const bool around = look == QLatin1String("split") || look == QLatin1String("mirror");
        s.film(full);
        s.box({8, 62, 304, 112}, QColor(23, 23, 23, 238), 8);
        if (look != QLatin1String("off"))
            wave(s, {22, 72, 276, around ? 76. : 62.}, look);
        s.timeline(22, around ? 110 : 138, 276, .35, QColor(255, 255, 255, 120));
        s.pause({160, 162}, 6, s.ink);
        if (picture == P::SlowWaveforms) // a network drive and what is read from it
        {
            s.box({18, 10, 66, 40}, QColor(0, 0, 0, 200), 5, s.ink, 1.5);
            s.box({66, 34, 10, 7}, QColor(0x7dffb0), 2);
            s.line({28, 23}, {62, 23}, s.ink, 4);
            for (int i = 0; i < (on ? 6 : 1); ++i)
                s.box({96. + 18 * i, 25, 10, 10}, s.ink, 5, s.panel);
        }
        break;
    }
    case P::SeekThumbnails:
        s.player(full);
        if (on)
        {
            s.box({152, 30, 136, 96}, s.panel, 5, s.ink, 1.5);
            s.film({156, 34, 128, 72}, 3, 3);
        }
        else
            s.box({192, 104, 56, 22}, s.panel, 5);
        s.label({192, 106, 56, 20}, QStringLiteral("1:07"), s.ink, 15);
        s.pointer({220, 146}, 1.3);
        break;
    case P::MessageOpacity:
    case P::PanelOpacity:
    default:
    {
        // The same compositions as in PlayerSurfaceTokens.
        const bool message = picture == P::MessageOpacity;
        const auto *style = context.style ? context.style(context.playerStyle) : nullptr;
        if (style && !style->followsOpacity)
            style = nullptr; // this style ignores the setting; show the classic panel
        QColor fill = !style ? (message ? QColor(Qt::black) : s.panel)
                    : message ? style->noticeColor : style->surfaceColor;
        const qreal strength = style ? context.playerTransparency / 100. : 1;
        fill.setAlphaF(float(1 - strength * (1 - (message ? .73 : .94) * value.toInt() / 100.)));
        const QColor onFill = style ? style->primaryText : s.ink;
        s.player(full);
        if (message)
        {
            s.box({84, 36, 152, 62}, fill, 31);
            s.label({84, 36, 152, 62}, QStringLiteral("1.5×"), onFill, 32);
        }
        else
        {
            s.box({170, 8, 140, 124}, fill, 8, QColor(255, 255, 255, 40));
            for (int i = 0; i < 4; ++i)
            {
                s.line({186, 28. + 28 * i}, {258. - 14 * (i % 2), 28. + 28 * i}, onFill, 6);
                s.box({274, 21. + 28 * i, 24, 14}, i % 2 ? onFill : QColor(255, 255, 255, 80), 7);
            }
        }
        break;
    }
    }
}

void drawLibrary(Scene &s, P picture, const QVariant &value)
{
    const bool on = value.toBool();
    const QRectF win(30, 14, 260, 152);
    switch (picture)
    {
    case P::OneInstance:
    case P::OneInstanceFiles:
        s.desktop();
        if (on)
            s.player({80, 14, 226, 127}, .1, 1);
        else
        {
            s.player({14, 8, 190, 107}, .6);
            s.player({122, 44, 188, 106}, .1, 1);
        }
        if (picture == P::OneInstanceFiles)
        {
            s.folder({8, 96, 66, 54});
            s.arrow({70, 110}, {116, 84}, s.ink, 6);
        }
        break;
    case P::Enqueue:
        s.backdrop();
        s.queue({150, 16, 156, 148}, 6, on ? 1 : 5, 5);
        s.document({24, 54, 58, 72}, false);
        s.play({52, 90}, 14, s.accent);
        s.arrow({88, 92}, {142, 134}, s.accent, 5);
        break;
    case P::FolderQueue:
        s.backdrop();
        s.folder({18, 48, 92, 78});
        s.film({38, 76, 54, 32}, 0, 2);
        s.arrow({116, 90}, {150, 90}, s.accent, 5);
        s.queue({158, 16, 148, 148}, on ? 6 : 1, 0);
        break;
    case P::SaveRecent:
        s.backdrop();
        s.document({80, 12, 160, 156}, false);
        for (int i = 0; on && i < 5; ++i)
        {
            const qreal y = 22 + 29 * i;
            s.film({90, y, 40, 22}, i, 2);
            s.line({140, y + 6}, {226. - (i % 2) * 18, y + 6}, s.text, 4);
            s.line({140, y + 17}, {226, y + 17}, s.faint, 4);
            s.line({140, y + 17}, {158. + 14 * i, y + 17}, s.accent, 4);
        }
        break;
    case P::ContinueWatching:
    {
        s.backdrop();
        WindowLook look;
        look.tiles = false;
        const QRectF r = s.library(win, look).adjusted(8, 16, -6, 0);
        s.p.save();
        s.p.setClipRect(win.adjusted(0, 0, 0, -1), Qt::IntersectClip);
        s.tiles(r.translated(0, on ? 62 : 0), 9);
        if (on)
        {
            s.box({r.x() - 4, r.y() - 5, r.width() + 7, 54}, Qt::transparent, 4, s.accent, 2);
            for (int i = 0; i < 3; ++i)
            {
                const QRectF tile(r.x() + i * 63, r.y(), 57, 34);
                s.film(tile, i + 1, 3);
                s.line({tile.x() + 2, 71}, {tile.right() - 2, 71}, s.faint, 5);
                s.line({tile.x() + 2, 71}, {tile.x() + 16 + 14 * i, 71}, s.accent, 5);
            }
        }
        s.p.restore();
        break;
    }
    case P::Metadata:
        s.backdrop();
        s.box({22, 34, 112, 112}, s.faint, 6);
        if (on)
        {
            s.film({22, 34, 112, 112}, 4, 6);
            s.cloud({244, 58}, 32, s.accent);
            s.arrow({206, 80}, {146, 94}, s.accent, 5);
            s.line({152, 118}, {294, 118}, s.text, 7);
            s.line({152, 138}, {244, 138}, s.soft, 6);
        }
        else
        {
            s.note({78, 88}, 28, s.soft);
            s.line({152, 118}, {212, 118}, s.soft, 7);
        }
        break;
    case P::WebLinks:
        s.backdrop();
        s.box({20, 10, 280, 30}, s.base, 15, s.soft);
        s.label({34, 10, 240, 30}, QStringLiteral("https://…/watch"), s.text, 16, Qt::AlignLeft | Qt::AlignVCenter);
        s.arrow({160, 44}, {160, 66}, s.accent);
        if (on)
        {
            s.film({78, 72, 164, 98}, 0, 5);
            s.sign({160, 120}, 22);
            s.play({158, 120}, 10, s.ink);
        }
        else
        {
            s.box({78, 72, 164, 98}, s.base, 5, s.soft);
            s.cross({160, 120}, 18);
        }
        break;
    case P::UpdateCheck:
        s.backdrop();
        s.library({16, 44, 190, 118});
        s.cloud({258, 50}, 34, on ? s.accent : s.faint);
        if (on)
        {
            s.arrow({250, 80}, {212, 108}, s.accent, 5);
            s.box({232, 104, 48, 48}, s.accent, 24);
            s.arrow({256, 114}, {256, 143}, s.accentInk, 5);
        }
        break;
    case P::UpdateDays:
    {
        const int days = std::max(1, value.toInt());
        s.backdrop();
        s.box({74, 10, 172, 160}, s.base, 6, s.soft);
        s.box({74, 10, 172, 24}, s.accent, 5);
        for (int i = 0; i < 28; ++i)
            s.box({84 + (i % 7) * 22., 44 + (i / 7) * 31., 18, 24}, i % days ? s.faint : s.accent, 3);
        break;
    }
    case P::MiddleScroll:
    {
        const QRectF list(56, 8, 208, 164);
        s.backdrop();
        s.box(list, s.base, 5, s.soft);
        s.p.save();
        s.p.setClipRect(list.adjusted(1, 1, -1, -1), Qt::IntersectClip);
        for (int i = 0; i < 9; ++i)
        {
            const qreal y = (on ? 2 : 16) + 25 * i;
            s.film({66, y, 32, 18}, i, 2);
            s.line({108, y + 9}, {226. - 14 * (i % 3), y + 9}, s.text, 4);
        }
        s.p.restore();
        s.box({252, on ? 74. : 16., 7, 48}, s.soft, 3);
        if (on)
        {
            s.box({134, 62, 48, 48}, s.window, 24, s.accent, 3);
            s.shape({{158, 68}, {151, 77}, {165, 77}}, s.accent);
            s.shape({{158, 104}, {151, 95}, {165, 95}}, s.accent);
            s.box({154, 82, 8, 8}, s.accent, 4);
            s.arrow({202, 86}, {202, 142}, s.accent, 5);
        }
        break;
    }
    case P::FolderDrop:
        s.backdrop();
        if (on)
        {
            s.library(win);
            s.p.fillRect(win, QColor(0, 0, 0, 130));
            for (int i = 0; i < 2; ++i)
            {
                const QRectF choice(52 + 112 * i, 40, 104, 84);
                s.box(choice, s.base, 8, s.accent, 2.5);
                if (!i)
                    s.play({choice.center().x() - 3, choice.center().y()}, 20, s.accent);
                for (int k = 0; i && k < 4; ++k)
                    s.film({choice.x() + 17 + 36 * (k % 2), choice.y() + 18 + 26 * (k / 2), 32, 21}, k, 2);
            }
        }
        else
            s.player(win, .02, 1);
        s.folder({14, 114, 60, 48});
        s.pointer({62, 142}, 1.4);
        break;
    case P::RememberTracks:
        s.backdrop();
        for (int file = 0; file < 2; ++file)
        {
            const qreal x = 14 + 160 * file;
            s.film({x, 12, 132, 60}, file * 2, 5);
            for (int track = 0; track < 3; ++track)
            {
                const qreal y = 84 + 30 * track;
                const bool chosen = file && !on ? track == 0 : track > 0;
                s.box({x, y, 20, 20}, chosen ? s.accent : s.base, 4, s.soft);
                if (chosen)
                    s.check({x + 10, y + 10}, 6, s.accentInk);
                s.line({x + 32, y + 10}, {x + 126, y + 10}, s.faint, 5);
                s.line({x + 32, y + 10}, {x + (chosen && track ? 60. + 26 * track : 78.), y + 10}, s.text, 5);
            }
        }
        if (on)
            s.arrow({146, 124}, {172, 124}, s.accent);
        break;
    case P::HoverPreview:
    default:
        s.backdrop();
        s.tiles({14, 12, 292, 0}, 9);
        if (on)
        {
            s.box(QRectF(96, 4, 130, 88), s.base, 6, s.accent, 2.5);
            s.film({100, 8, 122, 70}, 3, 3);
            s.line({104, 85}, {218, 85}, s.faint, 5);
            s.line({104, 85}, {150, 85}, s.accent, 5);
            s.sign({160, 42}, 16);
            s.play({158, 42}, 8, s.ink);
        }
        s.pointer({182, 50}, 1.5);
        break;
    }
}

// The player panel in its real style, see SurfaceStylePreview.
QImage surface(P picture, const QVariant &value, const PictureContext &context, const QSize &pixels)
{
    const auto *current = !context.style ? nullptr
        : context.style(picture == P::PlayerStyle ? value.toString() : context.playerStyle);
    if (!current)
        return {};
    SurfaceStyle style = *current;
    qreal strength = context.playerTransparency / 100.;
    bool blur = context.playerBlur;
    if (picture != P::PlayerStyle)
    {
        // Show what the setting does even while the chosen style ignores it.
        if (picture == P::PlayerBlur ? !style.glass : !style.translucent())
            if (const auto *glass = context.style(QStringLiteral("frosted")))
                style = *glass;
        if (picture == P::PlayerBlur)
            blur = value.toBool();
        if (strength == 0)
            strength = 1;
        if (picture == P::PlayerTransparency)
            strength = value.toInt() / 100.;
        else if (picture == P::ReduceTransparency && value.toBool())
            strength = 0;
    }
    if (!blur && style.glass) // the fallback of PlayerSurface: the plain colour
        style.glass = style.followsOpacity = false;
    return SurfaceStylePreview::render(style, pixels, 1, strength).toImage();
}

}

bool SettingPictures::usesModel(SettingPicture picture)
{
    return picture == P::ColorScheme || picture == P::InterfaceScale
        || picture == P::AudioAnalysis
        || (picture >= P::SubtitlesOn && picture <= P::OsdPosition);
}

void SettingPictures::request(terrikon::SettingsPreviewModel &model, SettingPicture picture,
                              const QVariant &before, const QVariant &after, const PictureContext &context)
{
    if (picture == P::AudioAnalysis)
    {
        terrikon::AudioBarsSettingsPreview off, on;
        off.enabled = before.toBool();
        on.enabled = after.toBool();
        model.request(off, on);
        return;
    }
    if (picture >= P::OsdMessages && picture <= P::OsdPosition)
    {
        const auto draft = [&](const QVariant &value) {
            terrikon::OsdSettingsPreview preview;
            preview.title = qtr("Title");
            if (picture == P::OsdMessages)
                preview.enabled = value.toBool();
            else if (picture == P::OsdTitle)
                preview.showTitle = value.toBool();
            else
                preview.alignment = preview.alignmentFromVlc(value.toInt());
            return preview;
        };
        model.request(draft(before), draft(after));
        return;
    }
    if (picture >= P::SubtitlesOn && picture <= P::SubtitlePosition)
    {
        const auto draft = [&](const QVariant &value) {
            terrikon::SubtitleSettingsPreview preview = context.subtitles;
            const int number = value.toInt();
            switch (picture)
            {
            case P::SubtitlesOn:          preview.enabled = value.toBool(); break;
            case P::SubtitleFont:         preview.font.setFamily(value.toString()); break;
            case P::SubtitleSize:         preview.textScale = number; break;
            case P::SubtitleColor:        preview.foreground = QRgb(number); break;
            case P::SubtitleOutline:      preview.outlineThickness = number; break;
            case P::SubtitleOutlineColor: preview.outline = QRgb(number); break;
            case P::SubtitleShadow:       preview.shadow.setAlpha(value.toBool() ? 128 : 0); break;
            case P::SubtitleBackground:   preview.background.setAlpha(value.toBool() ? 128 : 0); break;
            default:                      preview.bottomMargin = subtitleMargin(number); break;
            }
            return preview;
        };
        model.request(draft(before), draft(after));
        return;
    }
    const auto draft = [&](const QVariant &value) {
        terrikon::InterfaceSettingsPreview preview;
        preview.palette = context.palette;
        if (picture == P::ColorScheme)
        {
            const int scheme = value.toInt(); // System, Day, Night
            preview.palette = schemePalette(scheme == 0
                ? QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark : scheme == 2);
        }
        else
            preview.scale = value.toInt() / 100.;
        return preview;
    };
    model.request(draft(before), draft(after));
}

QImage SettingPictures::paint(SettingPicture picture, const QVariant &value, const PictureContext &context,
                              const QSize &pixels)
{
    if (pixels.isEmpty() || usesModel(picture) || picture == P::None)
        return {};
    if (picture >= P::PlayerStyle && picture <= P::ReduceTransparency)
        return surface(picture, value, context, pixels);

    QImage image(pixels, QImage::Format_ARGB32_Premultiplied);
    image.fill(context.palette.color(QPalette::Window));
    QPainter painter(&image);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    painter.scale(pixels.width() / Scene::W, pixels.height() / Scene::H);
    painter.setClipRect(Scene::full());
    QPalette palette = context.palette;
    if (picture == P::Accent)
    {
        const QColor fill = accentFill(value.toString(), context);
        const bool light = SurfaceStyleCatalog::contrast(fill, Qt::white)
                        >= SurfaceStyleCatalog::contrast(fill, Qt::black);
        palette.setColor(QPalette::Highlight, fill);
        palette.setColor(QPalette::HighlightedText, light ? Qt::white : Qt::black);
    }
    Scene scene(painter, palette);
    switch (picture)
    {
    case P::LastFrame: case P::ContinuePlayback: case P::HoldSpeed: case P::EdgeSeek: case P::EdgeButtons:
    case P::NextCard: case P::PlaybackHints: case P::SeekHints: case P::ChapterSkip: case P::VolumeCap:
    case P::EscapeBack: case P::Lyrics: case P::EndControls: case P::LastPosition: case P::Waveform: case P::SlowWaveforms:
    case P::SeekThumbnails: case P::MessageOpacity: case P::PanelOpacity:
        drawPlayer(scene, picture, value, context);
        break;
    case P::OneInstance: case P::OneInstanceFiles: case P::Enqueue: case P::FolderQueue: case P::SaveRecent:
    case P::ContinueWatching: case P::Metadata: case P::WebLinks: case P::UpdateCheck: case P::UpdateDays:
    case P::MiddleScroll: case P::FolderDrop: case P::RememberTracks: case P::HoverPreview:
        drawLibrary(scene, picture, value);
        break;
    default:
        if (picture >= P::KeepPitch && picture <= P::WheelHorizontal)
            drawMedia(scene, picture, value, context);
        else
            drawWindow(scene, picture, value, pixels.width() / Scene::W);
        break;
    }
    return image;
}

}
