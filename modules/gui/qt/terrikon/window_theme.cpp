/*****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * ( at your option ) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/
#include "window_theme.hpp"

#include <QApplication>
#include <QPainter>
#include <QProxyStyle>
#include <QStyleOption>
#include <QStyleHints>
#include <algorithm>
#include <cmath>

namespace terrikon {

namespace
{
class DarkFusionStyle final : public QProxyStyle
{
public:
    DarkFusionStyle() : QProxyStyle(QStringLiteral("Fusion")) {}

    void drawPrimitive(PrimitiveElement element, const QStyleOption *option,
                       QPainter *painter, const QWidget *widget) const override
    {
        if (element == PE_IndicatorRadioButton)
            if (const auto *button = qstyleoption_cast<const QStyleOptionButton *>(option))
                if (WindowTheme::paintDarkRadio(*painter, *button, qApp->styleHints()->colorScheme()))
                    return;
        QProxyStyle::drawPrimitive(element, option, painter, widget);
    }
};
}

namespace
{
double luminance(const QColor &color)
{
    const auto linear = [](int channel) {
        const double srgb = channel / 255.0;
        return srgb <= 0.04045 ? srgb / 12.92 : std::pow((srgb + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(color.red()) + 0.7152 * linear(color.green())
         + 0.0722 * linear(color.blue());
}

double contrast(const QColor &fg, const QColor &bg)
{
    const auto a = luminance(fg), b = luminance(bg);
    return (std::max(a, b) + 0.05) / (std::min(a, b) + 0.05);
}

QColor opaqueOn(const QColor &fg, const QColor &bg)
{
    const double alpha = fg.alphaF();
    const auto mix = [alpha](int f, int b) { return qRound(f * alpha + b * (1 - alpha)); };
    return QColor(mix(fg.red(), bg.red()), mix(fg.green(), bg.green()), mix(fg.blue(), bg.blue()));
}
}

bool WindowTheme::paintDarkRadio(QPainter &painter, const QStyleOptionButton &button,
                                  Qt::ColorScheme scheme)
{
    // Windows reports Unknown in High Contrast; leave that and light mode
    // to the base style. Do not recolor disabled controls either.
    if (scheme != Qt::ColorScheme::Dark || !button.state.testFlag(QStyle::State_Enabled))
        return false;
    const QRectF bounds(button.rect);
    const qreal radius = std::min(bounds.width(), bounds.height()) / 2 - 1;
    if (radius < 3)
        return false;

    const QColor bg = button.palette.window().color().toRgb();
    const QColor text = opaqueOn(button.palette.windowText().color(), bg);
    const QColor black(Qt::black), white(Qt::white);
    const QColor fallback = contrast(black, bg) > contrast(white, bg) ? black : white;
    const int gray = qGray(text.rgb());
    QColor outline(gray, gray, gray);
    if (contrast(outline, bg) < 3)
        outline = fallback;
    QColor dot = opaqueOn(button.palette.accent().color(), bg);
    if (contrast(dot, bg) < 3)
        dot = contrast(text, bg) >= 3 ? text : fallback;

    qreal width = std::clamp(radius * 0.27, 1.65, 2.5);
    if (button.state.testFlag(QStyle::State_HasFocus)
        && button.state.testFlag(QStyle::State_KeyboardFocusChange))
        width += 0.65;
    const qreal inner = radius - width;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(outline);
    painter.drawEllipse(bounds.center(), radius, radius);
    painter.setBrush(bg);
    painter.drawEllipse(bounds.center(), inner, inner);
    if (button.state.testFlag(QStyle::State_On))
    {
        painter.setBrush(dot);
        painter.drawEllipse(bounds.center(), inner * 0.55, inner * 0.55);
    }
    painter.restore();
    return true;
}

QIcon WindowTheme::categoryIcon(const QIcon &source, const QSize &size,
                                qreal dpr, const QPalette &palette)
{
    QIcon result;
    for (const auto group : {QPalette::Active, QPalette::Disabled})
    {
        auto pixmap = source.pixmap(size, dpr);
        if (pixmap.isNull())
            return source;
        QPainter painter(&pixmap);
        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        painter.fillRect(QRectF(QPointF(), pixmap.deviceIndependentSize()),
                         palette.brush(group, QPalette::ButtonText));
        painter.end();
        result.addPixmap(pixmap, group == QPalette::Disabled ? QIcon::Disabled : QIcon::Normal);
    }
    return result;
}

void WindowTheme::install(QApplication &app, bool automaticStyle)
{
    if (!automaticStyle)
        return;

    // MainCtx already requests the preferred scheme via QStyleHints.
    // Qt and the system own the palette and native window/menu rendering,
    // including High Contrast. Fusion follows the Qt palette in dark mode.
    if (app.styleHints()->colorScheme() == Qt::ColorScheme::Dark)
        QApplication::setStyle(new DarkFusionStyle);

    // Keep the player menu spacing without overriding native colours.
    app.setStyleSheet(QStringLiteral(
        "QMenu { padding: 6px 0px; }"
        "QMenu::item { padding: 7px 32px 7px 30px; }"
        "QMenu::separator { height: 1px; margin: 5px 12px; }"
        "QMenu::icon { padding-left: 10px; }"
        "QMenu::indicator { width: 14px; height: 14px; left: 9px; }"));
}

}
