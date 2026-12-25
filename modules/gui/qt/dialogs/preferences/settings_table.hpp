// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef VLC_QT_SETTINGS_TABLE_HPP
#define VLC_QT_SETTINGS_TABLE_HPP

#include <vector>

namespace prefs
{

enum class SettingPicture
{
    // Drawn by SettingsPreviewModel on its worker thread
    ColorScheme, InterfaceScale, AudioAnalysis,
    // Drawn by SurfaceStylePreview with the real style
    PlayerStyle, PlayerTransparency, PlayerBlur, ReduceTransparency,
    // Small drawings, see settings_pictures.cpp
    Accent, Language, Layout, MinimalView, TitleBar, MenuBar, PinControls, EmbedVideo, ResizeToVideo,
    TrayIcon, Notification, AutoRaise, WidgetStyle, PauseMinimized, Skin,
    WindowTransparency, ContentTransparency, BlurKind, BlurAmount, Unfocused,
    OneInstance, OneInstanceFiles, Enqueue, LastFrame, FolderQueue, ContinuePlayback,
    SaveRecent, ContinueWatching, Metadata, WebLinks, UpdateCheck, UpdateDays,
    HoldSpeed, EdgeSeek, EdgeButtons, NextCard, PlaybackHints, SeekHints, MiddleScroll,
    ChapterSkip, VolumeCap, EscapeBack, FolderDrop, RememberTracks, Lyrics, EndControls, LastPosition,
    SlowWaveforms, HoverPreview,
    Waveform, SeekThumbnails, MessageOpacity, PanelOpacity, LeaveToPip, RoundedPip,
    MinimizeVideo, MinimizeMusic, HandCursor,
    Journal, Workaround, PreviewPanel,
    // Drawn by SettingsPreviewModel, with the other subtitle settings
    SubtitlesOn, SubtitleFont, SubtitleSize, SubtitleColor, SubtitleOutline, SubtitleOutlineColor,
    SubtitleShadow, SubtitleBackground, SubtitlePosition, OsdMessages, OsdTitle, OsdPosition,
    // Small drawings, see settings_media_pictures.cpp
    KeepPitch, Normalize, NormalizeLevel, ReplayGain,
    Fullscreen, Decorations, Deinterlace, DeinterlaceMode, AspectRatio,
    SnapshotFolder, SnapshotPrefix, SnapshotNumbers, SnapshotFormat,
    SecondSubtitlesPlace, SecondSubtitlesOffset, PostProcessing, LoopFilter,
    WheelVertical, WheelHorizontal,
    None, // a picture would not explain anything
};

enum class SettingsPage { Interface, Audio, Video, Subtitles, Input, Hotkeys };

enum class SettingApplies { AfterSave, NextMedia, Restart };

// One row per setting of a page. Adding a setting to a page is one row here
// and, unless an existing picture fits, one drawing.
struct SettingInfo
{
    const char *control;    // object name of its main control
    const char *option;     // VLC option, or null when stored elsewhere
    SettingPicture picture;
    SettingApplies applies;
    const char *text;       // one plain sentence
    const char *name = nullptr;     // when the control has no label of its own
    int fallback = 0;               // default control value without an option
    // Stored values for the first picture and for the second one while the
    // setting still equals the first. By default: the default value, and
    // another value the control can take.
    const char *plain = nullptr;
    const char *example = nullptr;
};

const std::vector<SettingInfo> &settingsTable(SettingsPage page);

}

#endif
