// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
// Stands in for the player behind the real Preferences dialog. Options are
// read and written through config_*(), see settings_page.cpp.

#include "qt.hpp"
#include "style/surface_style_registry.hpp"
#include "terrikon/compatibility.hpp"
#include "util/color_scheme_model.hpp"

#include <QObject>

#include <optional>

class MediaLib : public QObject
{
public:
    void reload() {}
};

class MainCtx : public QObject
{
    Q_OBJECT
public:
    explicit MainCtx(const QString &styles) : m_styles(styles) { m_styles.reload(); }

    // Kept outside the options, in the settings file of the player.
    int writes = 0;
    bool video = true, music = true, hand = true, pinned = false;
    double scale = 1;

    bool pipOnMinimizeVideo() const { return video; }
    bool pipOnMinimizeMusic() const { return music; }
    bool isPointingCursor() const { return hand; }
    void setPipOnMinimizeVideo(bool v) { video = v; ++writes; }
    void setPipOnMinimizeMusic(bool v) { music = v; ++writes; }
    void setPointingCursor(bool v) { hand = v; ++writes; }

    struct WindowLook
    {
        double transparency = 0;
        double contentTransparency = 0;
        int blurType = 0;
        int blur = 0;
        bool transparentUnfocused = false;
    };
    std::optional<WindowLook> windowLook;
    void setWindowLookPreview(std::optional<WindowLook> look) { windowLook = look; }

    double windowTransparency() const { return config_GetFloat("qt-window-transparency"); }
    double windowContentTransparency() const { return config_GetFloat("qt-window-content-transparency"); }
    int windowBlurType() const { return config_GetInt("qt-window-blur-type"); }
    int windowBlur() const { return config_GetInt("qt-window-blur"); }
    bool windowTransparentUnfocused() const { return config_GetInt("qt-window-transparent-unfocused"); }
    double overlayOpacity() const { return config_GetFloat("qt-overlay-opacity"); }
    double panelOpacity() const { return config_GetFloat("qt-panel-opacity"); }
    void setWindowTransparency(double v) { config_PutFloat("qt-window-transparency", v); }
    void setWindowContentTransparency(double v) { config_PutFloat("qt-window-content-transparency", v); }
    void setWindowBlurType(int v) { config_PutInt("qt-window-blur-type", v); }
    void setWindowBlur(int v) { config_PutInt("qt-window-blur", v); }
    void setWindowTransparentUnfocused(bool v) { config_PutInt("qt-window-transparent-unfocused", v); }
    void setOverlayOpacity(double v) { config_PutFloat("qt-overlay-opacity", v); }
    void setPanelOpacity(double v) { config_PutFloat("qt-panel-opacity", v); }

    struct PlayerAppearance
    {
        QString preset;
        int transparency;
        bool blur;
        bool reduceTransparency;
        QString accent;
    };
    std::optional<PlayerAppearance> appearance;
    void setPlayerAppearancePreview(std::optional<PlayerAppearance> look) { appearance = std::move(look); }
    QString option(const char *name) const
    {
        char *value = config_GetPsz(name);
        const QString result = qfu(value);
        free(value);
        return result;
    }
    QString playerSurfacePreset() const { return m_styles.catalog().effective(option("qt-player-surface-preset")).id; }
    QString accentColor() const { return option("qt-accent-color"); }
    SurfaceStyleRegistry *surfaceStyles() { return &m_styles; }

    double getIntfUserScaleFactor() const { return scale; }
    double getMinIntfUserScaleFactor() const { return .3; }
    double getMaxIntfUserScaleFactor() const { return 3; }
    void setIntfUserScaleFactor(double v) { scale = v; }
    void setPinVideoControls(bool v) { pinned = v; }
    ColorSchemeModel *getColorScheme() { return &m_scheme; }

    bool hasMediaLibrary() const { return true; }
    MediaLib *getMediaLibrary() { return &m_library; }
    void reloadPrefs() {}
    void reloadFromSettings() {}

    bool compatibilityActive(terrikon::CompatibilityId) const { return false; }
    static bool compatibilitySupportedHere(terrikon::CompatibilityId) { return true; }
    static QString compatibilityName(terrikon::CompatibilityId id)
    { return QLatin1String(terrikon::compatibilityRules[size_t(id)].id); }
    static QString compatibilityReason(terrikon::CompatibilityId) { return QStringLiteral("Reason"); }

signals:
    void compatibilityChanged();
    void askToQuit();

private:
    SurfaceStyleRegistry m_styles;
    ColorSchemeModel m_scheme;
    MediaLib m_library;
};
