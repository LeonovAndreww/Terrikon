/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "qt.hpp"
#include <memory>
#include <vlc_player.h>
#include <vlc_cxx_helpers.hpp>
#include <QAbstractListModel>
#include <QCoreApplication>
#include <QQmlEngine>
#include <QSettings>
#include <QTemporaryDir>
#include <limits>
#include <cassert>

#define private public
#include "player/input_models.hpp"
#undef private

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir temp;
    assert(temp.isValid());
    QSettings settings(temp.filePath("gains.ini"), QSettings::IniFormat);

    // Muted track remembers its gain without touching the live player.
    // Construct only that state, then exercise the real model API and INI.
    TrackListModel model(nullptr);
    char name[] = "Mic";
    vlc_player_track track{};
    track.name = name;
    track.selected = true;
    model.m_data.append(TrackListModel::Data(&track));
    model.m_data[0].m_muted = true;
    model.m_multiSelect = true;
    model.m_settings = &settings;
    model.m_settingsKey = QStringLiteral("audio");
    const auto row = model.index(0);
    const auto role = TrackListModel::VolumeRole;
    const auto gain = [&] { return model.data(row, role).toFloat(); };

    assert(model.setData(row, 1.25f, role) && gain() == 1.25f);
    assert(!model.setData(row, QStringLiteral("not a number"), role));
    assert(!model.setData(row, std::numeric_limits<float>::infinity(), role));
    assert(!model.setData(row, std::numeric_limits<float>::quiet_NaN(), role));
    assert(gain() == 1.25f);
    const QString key = QStringLiteral("audio-volumes");
    const QString mic = QStringLiteral("Mic");
    assert(settings.value(key).toMap().value(mic).toFloat() == 1.25f);

    settings.setValue(key, QVariantMap{{mic, QStringLiteral("bad saved gain")}});
    model.applyRemembered();
    assert(gain() == 1.25f);
}
