// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef TERRIKON_PLAYER_STYLE_EDITOR_HPP
#define TERRIKON_PLAYER_STYLE_EDITOR_HPP

#include <QString>

class QWidget;
namespace Terrikon { class PlayerStyles; }

QString editPlayerStyle(QWidget *parent, Terrikon::PlayerStyles &catalog,
                        const QString &selectedId, bool duplicate);

#endif
