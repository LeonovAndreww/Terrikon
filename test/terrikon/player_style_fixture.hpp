// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../../modules/gui/qt/terrikon/player_styles.hpp"

#include <QDir>
#include <QFileInfo>

#include <cassert>

inline QVariantMap playerStyleFixture(const char *qmlFile)
{
    using Terrikon::PlayerStyles;
    const auto path = QDir(QFileInfo(QString::fromLocal8Bit(qmlFile)).absolutePath());
    const PlayerStyles styles({}, path.absoluteFilePath(
        QStringLiteral("../../modules/gui/qt/style/presets/player-styles.json")));
    assert(styles.errors().isEmpty());
    QVariantMap result;
    for (const auto &entry : styles.entries())
        result.insert(entry.id, entry.style.tokens());
    return result;
}
