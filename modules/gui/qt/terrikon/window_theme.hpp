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
#ifndef TERRIKON_WINDOW_THEME_HPP
#define TERRIKON_WINDOW_THEME_HPP

#include <QIcon>
#include <QPalette>

class QApplication;
class QPainter;
class QStyleOptionButton;

namespace terrikon {

/* App-owned widget styling. Explicit Qt styles keep their own layout;
 * palette and window decorations are always left to Qt and the system. */
struct WindowTheme
{
    static void install(QApplication &app, bool automaticStyle);
    // Empty style selects the system default and restores automatic updates.
    // Named styles are explicit, even if they match the system default.
    static bool applyStyle(QApplication &app, const QString &style);
    static bool paintDarkRadio(QPainter &, const QStyleOptionButton &, Qt::ColorScheme);
    static QIcon categoryIcon(const QIcon &, const QSize &, qreal dpr, const QPalette &);
};

}

#endif
