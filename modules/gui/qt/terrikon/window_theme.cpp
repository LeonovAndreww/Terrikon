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
        if (element == PE_IndicatorRadioButton
            && qApp->styleHints()->colorScheme() == Qt::ColorScheme::Dark)
        {
            if (const auto *button = qstyleoption_cast<const QStyleOptionButton *>(option))
            {
                QStyleOptionButton adjusted(*button);
                adjusted.palette = WindowTheme::radioPalette(
                    button->palette, button->state.testFlag(State_On));
                QProxyStyle::drawPrimitive(element, &adjusted, painter, widget);
                return;
            }
        }
        QProxyStyle::drawPrimitive(element, option, painter, widget);
    }
};
}

QPalette WindowTheme::radioPalette(const QPalette &palette, bool selected)
{
    QPalette result(palette);
    for (const auto group : {QPalette::Active, QPalette::Inactive, QPalette::Disabled})
    {
        // Fusion fills the indicator with Base and draws the checked dot
        // with Text. Change just the primitive, not the widget/application.
        result.setBrush(group, QPalette::Base, palette.brush(group, QPalette::Window));
        if (selected && group != QPalette::Disabled)
            result.setBrush(group, QPalette::Text, palette.brush(group, QPalette::Accent));
    }
    return result;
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
