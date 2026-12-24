// SPDX-License-Identifier: GPL-2.0-or-later
#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "settings_table.hpp"

#include <vlc_common.h>

namespace prefs
{

const std::vector<SettingInfo> &settingsTable()
{
    using P = SettingPicture;
    constexpr auto Save = SettingApplies::AfterSave;
    constexpr auto Next = SettingApplies::NextMedia;
    constexpr auto Restart = SettingApplies::Restart;
    static const std::vector<SettingInfo> table {
    {"settingsPreview", "qt-settings-preview", P::PreviewPanel, Save,
     N_("Shows this panel with pictures of the setting you are looking at.")},

    // Look and feel
    {"langCombo", nullptr, P::Language, Restart,
     N_("The language of the player's menus and windows.")},
    {"modernButton", nullptr, P::Layout, Save,
     N_("Modern keeps the window plain. Classic adds a title bar and a menu bar, and keeps the video controls in place."),
     N_("Layout")},
    {"minimalviewBox", "qt-minimal-view", P::MinimalView, Save,
     N_("Shows only the picture, without the bars and buttons around it.")},
    {"titleBarCheckBox", "qt-titlebar", P::TitleBar, Save,
     N_("Uses the title bar of the system instead of the buttons inside the player window.")},
    {"menuBarCheck", "qt-menubar", P::MenuBar, Save,
     N_("Keeps a row of menus at the top of the window.")},
    {"pinVideoControlsCheckbox", "qt-pin-controls", P::PinControls, Save,
     N_("Keeps the controls below the video instead of over the picture, so they never hide.")},
    {"embedVideo", "embedded-video", P::EmbedVideo, Next,
     N_("Plays the video inside the player window. When off, the video gets a window of its own.")},
    {"resizingBox", "qt-video-autoresize", P::ResizeToVideo, Restart,
     N_("Changes the size of the player window to match the video.")},
    {"systrayBox", "qt-system-tray", P::TrayIcon, Restart,
     N_("Adds a player icon next to the clock.")},
    {"notificationCombo", "qt-notification", P::Notification, Restart,
     N_("Shows a small message with the title when the next file starts."), nullptr, 0, "0"},
    {"autoRaiseComboBox", "qt-auto-raise", P::AutoRaise, Save,
     N_("Brings the player in front of other windows when playback starts."), nullptr, 0, "0"},
    {"stylesCombo", nullptr, P::WidgetStyle, Save,
#ifdef _WIN32
     N_("Changes the look of buttons and lists in windows like this one, until the player is closed.")},
#else
     N_("Changes the look of buttons and lists in windows like this one.")},
#endif
    {"fsController", "qt-fs-controller", P::NoEffect, Save,
     N_("Only skins use this option. In this interface the controls always appear when you move the mouse.")},
    {"pauseMinimizedBox", "qt-pause-minimized", P::PauseMinimized, Restart,
     N_("Pauses playback while the window is minimized.")},
    {"fileSkin", "skins2-last", P::Skin, Restart,
     N_("The file that draws the player when a custom skin is used.")},
    {"intfScaleFactorSpinBox", nullptr, P::InterfaceScale, Save,
     N_("Makes the text, buttons and covers of the player larger or smaller."), nullptr, 100, nullptr, "150"},
    {"qt-window-transparency", "qt-window-transparency", P::WindowTransparency, Save,
     N_("How much of the desktop shows through the side bar."), nullptr, 0, "0"},
    {"qt-window-content-transparency", "qt-window-content-transparency", P::ContentTransparency, Save,
     N_("How much of the desktop shows through the main area, behind the tiles and lists."),
     nullptr, 0, "0", "60"},
    {"qt-window-blur-type", "qt-window-blur-type", P::BlurKind, Save,
     N_("How the desktop looks through the transparent parts of the window."), nullptr, 0, "2"},
    {"qt-window-blur", "qt-window-blur", P::BlurAmount, Save,
     N_("How much the desktop behind the window is blurred."), nullptr, 0, "0"},
    {"qt-window-transparent-unfocused", "qt-window-transparent-unfocused", P::Unfocused, Save,
     N_("The window stays transparent while you work in another one.")},

    // Appearance
    {"colorSchemeComboBox", nullptr, P::ColorScheme, Save,
     N_("Light or dark colors for the player. System follows the choice made in the system.")},
    {"playerStyleList", "qt-player-surface-preset", P::PlayerStyle, Save,
     N_("The material and shape of the panels shown over a video.")},
    {"playerTransparencySpin", "qt-player-transparency", P::PlayerTransparency, Save,
     N_("How much of the video shows through the panels over it. Styles with solid panels do not change."),
     nullptr, 0, "0"},
    {"playerBlurCheck", "qt-glass-effects", P::PlayerBlur, Save,
     N_("Blurs what is behind glass panels. When off, the panels are solid, which is easier for the computer.")},
    {"playerReduceTransparencyCheck", "qt-player-reduce-transparency", P::ReduceTransparency, Save,
     N_("Makes the panels over a video solid, so that text on them is easier to read.")},
    {"accentColorMode", "qt-accent-color", P::Accent, Save,
     N_("The color of selected items, sliders and switches.")},

    // The player
    {"qt-waveform-style", "qt-waveform-style", P::Waveform, Save,
     N_("Draws the loudness of the sound along the time line, so that quiet and loud places are easy to find."),
     nullptr, 0, "off"},
    {"qt-seek-thumbnails", "qt-seek-thumbnails", P::SeekThumbnails, Save,
     N_("Shows a small picture from that moment when you point at the time line. The pictures are prepared in the background when a video from this computer is first played.")},
    {"qt-overlay-opacity", "qt-overlay-opacity", P::MessageOpacity, Save,
     N_("How solid the short messages over a video are."), nullptr, 0, "20"},
    {"qt-panel-opacity", "qt-panel-opacity", P::PanelOpacity, Save,
     N_("How solid the menus of the player, the queue and the clip panel are."), nullptr, 0, "20"},
    {"qt-back-to-pip", "qt-back-to-pip", P::LeaveToPip, Save,
     N_("The video goes on in a small view when you go back to the library. When off, it is paused.")},
    {"qt-pip-rounded", "qt-pip-rounded", P::RoundedPip, Next,
     N_("Rounds the corners of the small window that stays on top. Windows 10 always draws them square.")},

    // Play queue and instances
    {"treePlaylist", "playlist-tree", P::NoEffect, Save,
     N_("This interface always shows the queue as a plain list, so this option changes nothing here.")},
    {"OneInterfaceMode", "one-instance", P::OneInstance, Restart,
     N_("Starting the player again shows the window that is already open.")},
    {"oneInstanceFromFile", "one-instance-when-started-from-file", P::OneInstanceFiles, Restart,
     N_("Files opened from a folder play in the window that is already open.")},
    {"EnqueueOneInterfaceMode", "playlist-enqueue", P::Enqueue, Save,
     N_("A file opened while the player is running waits at the end of the queue instead of playing at once.")},
    {"playPauseBox", "play-and-pause", P::LastFrame, Next,
     N_("A video stops on its last frame instead of closing or going to the next one.")},
    {"queueFolderNeighbors", "qt-queue-folder-neighbors", P::FolderQueue, Next,
     N_("Opening one file also adds the other files of its folder to the queue.")},
    {"continuePlaybackComboBox", "restore-playback-pos", P::ContinuePlayback, Next,
     N_("Whether a file you did not finish starts from where you stopped."), nullptr, 0, "0"},

    // Privacy and network
    {"saveRecentlyPlayed", "save-recentplay", P::SaveRecent, Next,
     N_("Remembers on this computer what you played and where you stopped.")},
    {"showContinueWatching", "qt-show-continue-watching", P::ContinueWatching, Save,
     N_("Home starts with a row of videos you have not finished.")},
    {"MetadataNetworkAccessMode", "metadata-network-access", P::Metadata, Next,
     N_("Looks for missing covers and track names on the internet. The names of what you play are sent to the services asked.")},
    {"resolveWebLinks", "qt-resolve-web-links", P::WebLinks, Save,
     N_("A link to a page with a video plays that video. The installed yt-dlp opens the page to find it.")},
    {"updatesBox", "qt-updates-notif", P::UpdateCheck, Restart,
     N_("Asks GitHub for a newer version when the player starts. Nothing is installed without your answer.")},
    {"updatesDays", "qt-updates-days", P::UpdateDays, Restart,
     N_("How many days pass between two checks for a newer version."),
     N_("Days between update checks"), 0, nullptr, "14"},

    // Gestures and hints
    {"qt-hold-speed", "qt-hold-speed", P::HoldSpeed, Save,
     N_("Press and hold the mouse button on a video to play it twice as fast. Release it to go back.")},
    {"qt-edge-double-click-seek", "qt-edge-double-click-seek", P::EdgeSeek, Save,
     N_("A double click near the left or right side of a video jumps back or forward.")},
    {"qt-edge-queue-buttons", "qt-edge-queue-buttons", P::EdgeButtons, Save,
     N_("Shows arrows at the sides of a video that open the previous and the next one.")},
    {"qt-next-video-card", "qt-next-video-card", P::NextCard, Save,
     N_("Shows which video comes next shortly before the end.")},
    {"qt-playback-hints", "qt-playback-hints", P::PlaybackHints, Save,
     N_("Shows a sign over the video when you pause, continue or change something with a key.")},
    {"qt-seek-hints", "qt-seek-hints", P::SeekHints, Save,
     N_("Shows how far a jump went.")},
    {"qt-middle-button-scroll", "qt-middle-button-scroll", P::MiddleScroll, Save,
     N_("Press the mouse wheel in a list and move the mouse to scroll it.")},
    {"qt-chapter-skip-card", "qt-chapter-skip-card", P::ChapterSkip, Save,
     N_("Offers a button to skip an opening or ending that is marked in the file.")},
    {"terrikon-volume-step-cap", "terrikon-volume-step-cap", P::VolumeCap, Save,
     N_("Volume keys and the mouse wheel stop at 100%. The slider still goes higher.")},
    {"qt-escape-back-to-library", "qt-escape-back-to-library", P::EscapeBack, Save,
     N_("The Escape key goes from the player back to the library.")},

    // Playback and library aids
    {"qt-folder-drop-chooser", "qt-folder-drop-chooser", P::FolderDrop, Save,
     N_("After you drop a folder on the player, it asks whether to play it or add it to the library.")},
    {"qt-remember-audio-tracks", "qt-remember-audio-tracks", P::RememberTracks, Next,
     N_("Audio tracks chosen in one file, and their volumes, are chosen again in files with the same track names.")},
    {"qt-auto-local-lyrics", "qt-auto-local-lyrics", P::Lyrics, Next,
     N_("Shows the words of a song when a file with them is on this computer. Nothing is downloaded.")},
    {"qt-last-playback-marker", "qt-last-playback-marker", P::LastPosition, Save,
     N_("Marks the place on the time line where you stopped last time. Click it to go there.")},
    {"qt-visualizer-audio-analysis", "qt-visualizer-audio-analysis", P::AudioAnalysis, Save,
     N_("Lets the bars of the visualizer move with the music. This needs a little processor time and does not change the sound.")},
    {"qt-waveforms-slow-files", "qt-waveforms-slow-files", P::SlowWaveforms, Next,
     N_("Draws sound waves for large files on network drives too. The whole file is read for this, which can slow playback down.")},
    {"qt-hover-video-previews", "qt-hover-video-previews", P::HoverPreview, Save,
     N_("A video in the library plays inside its tile while the pointer is over it.")},

    // Windows and pointer
    {"pipOnMinimizeVideo", nullptr, P::MinimizeVideo, Save,
     N_("When you minimize the player, the video goes on in a small window on top of the others."), nullptr, 1},
    {"pipOnMinimizeMusic", nullptr, P::MinimizeMusic, Save,
     N_("When you minimize the player, a small window with the cover and the buttons stays on top of the others."), nullptr, 1},
    {"pointingCursor", nullptr, P::HandCursor, Save,
     N_("The pointer becomes a hand over everything that can be clicked."), nullptr, 1},

    // Diagnostics and compatibility
    {"diagnosticsJournal", nullptr, P::Journal, Save,
     N_("Writes player events to a file on this computer, to help find the cause of a problem. Nothing is sent.")},
    {"terrikon-compat-vboxgl-gdi", "terrikon-compat-vboxgl-gdi", P::Workaround, Next,
     N_("Shows video in a simpler way inside VirtualBox, where the usual one can crash."), nullptr, 0, "0"},
    {"terrikon-compat-win7-raster", "terrikon-compat-win7-raster", P::Workaround, Restart,
     N_("Draws the interface without the graphics card on Windows 7 when desktop composition is off."), nullptr, 0, "0"},
    {"qt-win7-child-video", "qt-win7-child-video", P::Workaround, Restart,
     N_("Puts the video in a plain window on Windows 7 when desktop composition is off."), nullptr, 0, "0"},
    {"terrikon-compat-regexp-no-jit", "terrikon-compat-regexp-no-jit", P::Workaround, Restart,
     N_("Avoids a fast text search method that can crash when a background task ends."), nullptr, 0, "0"},
    {"terrikon-compat-x11-egl", "terrikon-compat-x11-egl", P::Workaround, Restart,
     N_("Uses another way to reach the graphics card on X11, so that video and interface can be combined."), nullptr, 0, "0"},
    {"terrikon-compat-wine-no-hang-dump", "terrikon-compat-wine-no-hang-dump", P::Workaround, Restart,
     N_("Saves no memory snapshot after a hang under Wine, where saving one can crash the player."), nullptr, 0, "0"},
    };
    return table;
}

}
