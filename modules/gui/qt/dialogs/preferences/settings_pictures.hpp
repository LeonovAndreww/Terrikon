// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef VLC_QT_SETTINGS_PICTURES_HPP
#define VLC_QT_SETTINGS_PICTURES_HPP

#include "settings_table.hpp"
#include "terrikon/settings_preview.hpp"

#include <QColor>
#include <QImage>
#include <QPalette>
#include <QVariant>

#include <functional>

struct SurfaceStyle;

namespace prefs
{

// The other values a picture depends on, read when it is drawn.
struct PictureContext
{
    QPalette palette;
    std::function<const SurfaceStyle *(const QString &)> style;
    QString playerStyle = QStringLiteral("classic");
    int playerTransparency = 100;
    bool playerBlur = true;
    QColor customAccent = Qt::blue;
    terrikon::SubtitleSettingsPreview subtitles;
    int secondPlace = -1, secondOffset = 100; // of the second subtitles
    double normalizationLevel = 2;
    struct Snapshot
    {
        QString folder, prefix, format;
        bool numbers = false;
    } snapshot;
};

class Scene;
// The settings of sound, video, input and hotkeys.
void drawMedia(Scene &scene, SettingPicture picture, const QVariant &value, const PictureContext &context);

// The samples are 216 lines high; the setting counts pixels of a full screen.
inline int subtitleMargin(int pixels) { return pixels / 5; }

namespace SettingPictures
{
// Whether the picture comes from SettingsPreviewModel, through request().
bool usesModel(SettingPicture picture);
quint64 request(terrikon::SettingsPreviewModel &model, SettingPicture picture,
                const QVariant &before, const QVariant &after, const PictureContext &context);

// A still picture of the setting at `value`, for a 16:9 size. No media,
// player, file or network is read.
QImage paint(SettingPicture picture, const QVariant &value, const PictureContext &context,
             const QSize &pixels);
}

}

#endif
