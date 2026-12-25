// SPDX-License-Identifier: GPL-2.0-or-later
#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "settings_table.hpp"

#include <vlc_common.h>

namespace prefs
{

namespace
{
using P = SettingPicture;
constexpr auto Save = SettingApplies::AfterSave;
constexpr auto Next = SettingApplies::NextMedia;
constexpr auto Restart = SettingApplies::Restart;

// At the top of every page.
constexpr SettingInfo previewSwitch {"settingsPreview", "qt-settings-preview", P::PreviewPanel, Save,
     N_("Shows this panel with pictures of the setting you are looking at.")};

const std::vector<SettingInfo> &interfaceTable()
{
    static const std::vector<SettingInfo> table {
    previewSwitch,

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
    {"qt-autoplay-policy", "qt-autoplay-policy", P::EndControls, Save,
     N_("The last video stays on its final frame, and the queue has an Autoplay switch. When off, playback just stops at the end.")},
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
    {"hangDumps", nullptr, P::None, Save,
     N_("Saves a part of the player's memory to a file when it stops responding, while the journal is on. The file can contain names of files, addresses and other private data. It stays on this computer unless you send it to someone."), nullptr, 1},
    {"crashDumps", nullptr, P::None, Restart,
     N_("Saves a part of the player's memory to a file when it crashes. The file can contain names of files, addresses and other private data. It stays on this computer unless you send it to someone."), nullptr, 1},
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

const std::vector<SettingInfo> &audioTable()
{
    static const std::vector<SettingInfo> table {
    previewSwitch,
    {"enableAudio", "audio", P::None, Restart,
     N_("Plays the sound. When off, the sound is not even decoded.")},
    {"resetVolumeCheckbox", nullptr, P::None, Restart,
     N_("The player always starts with the volume chosen here. When off, it keeps the volume you used last.")},
    {"volumeValue", nullptr, P::None, Restart,
     N_("The volume the player starts with, where 100% is the original loudness."), N_("Volume at the start"), 100},
    {"outputModule", "aout", P::None, Restart,
     N_("The way the sound gets to the system. Automatic suits almost every computer.")},
    {"fileName", "audiofile-file", P::None, Next,
     N_("The sound is written to this file instead of being played.")},
    {"spdifBox", "spdif", P::None, Next,
     N_("Sends Dolby Digital and DTS sound to a receiver as it is in the file. The receiver decodes it, so the volume and the effects of the player do not work.")},
    {"mmdevicePassthroughBox", "mmdevice-passthrough", P::None, Next,
     N_("Sends Dolby and DTS sound to a receiver as it is in the file. The receiver decodes it, so the volume and the effects of the player do not work.")},
    {"mmdevice-audio-device", "mmdevice-audio-device", P::None, Restart,
     N_("The speakers or headphones that play the sound.")},
    {"waveout-audio-device", "waveout-audio-device", P::None, Restart,
     N_("The speakers or headphones that play the sound.")},
    {"alsa-audio-device", "alsa-audio-device", P::None, Restart,
     N_("The speakers or headphones that play the sound.")},
    {"oss-audio-device", "oss-audio-device", P::None, Restart,
     N_("The speakers or headphones that play the sound.")},
    {"kai-audio-device", "kai-audio-device", P::None, Restart,
     N_("The speakers or headphones that play the sound.")},
    {"autoscaleBox", "audio-time-stretch", P::KeepPitch, Next,
     N_("Voices and music keep their pitch when you change the speed. When off, faster also sounds higher and slower sounds lower.")},
    {"volNormBox", nullptr, P::Normalize, Restart,
     N_("Turns the sound down where it is louder than the level set here. Quiet places stay as they are."),
     N_("Volume normalization")},
    {"volNormSpin", "norm-max-level", P::NormalizeLevel, Restart,
     N_("Sound louder than this level is turned down. A smaller number turns down more."),
     N_("Normalization level"), 0, nullptr, "0.5"},
    {"replayCombo", "audio-replay-gain-mode", P::ReplayGain, Restart,
     N_("Evens out the loudness of files that carry ReplayGain marks. Track treats every file on its own, Album keeps the differences within an album. Files without marks become a little quieter."),
     nullptr, 0, nullptr, "track"},
    {"visualisation", "audio-visual", P::None, Restart,
     N_("Shows moving shapes while music plays.")},
    {"preferredAudioLanguage", "audio-language", P::None, Restart,
     N_("The language of the sound that is chosen first when a file has several. Write codes separated by commas, for example en, ja.")},
    {"lastfm", nullptr, P::None, Restart,
     N_("Sends the artist and title of the music you play to your Last.fm account.")},
    {"lastfm_user_edit", "lastfm-username", P::None, Restart,
     N_("The name of your Last.fm account.")},
    {"lastfm_pass_edit", "lastfm-password", P::None, Restart,
     N_("The password of your Last.fm account. It is stored in the settings file without protection.")},
    };
    return table;
}

const std::vector<SettingInfo> &videoTable()
{
    static const std::vector<SettingInfo> table {
    previewSwitch,
    {"enableVideo", "video", P::None, Restart,
     N_("Shows the picture. When off, only the sound plays.")},
    {"fullscreen", "fullscreen", P::Fullscreen, Restart,
     N_("A video fills the whole screen as soon as it opens.")},
    {"windowDecorations", "video-deco", P::Decorations, Restart,
     N_("A video in a window of its own gets a title bar and borders. Nothing changes while it plays inside the player window.")},
    {"outputModule", "vout", P::None, Next,
     N_("The way the picture gets to the screen. Automatic suits almost every computer. Try another one if the picture is black or torn.")},
    {"fullscreenScreenBox", "qt-fullscreen-screennumber", P::None, Save,
     N_("The screen used for full screen. Automatic keeps the one the player is on.")},
    {"hwYUVBox", "directx-hw-yuv", P::None, Next,
     N_("The graphics card converts the colors of the picture. This matters only for the Direct3D9 output.")},
    {"deinterlaceBox", "deinterlace", P::Deinterlace, Restart,
     N_("Removes the comb pattern that old TV recordings show on moving things. Automatic does this only when the video says that it needs it."),
     nullptr, 0, "0", "1"},
    {"deinterlaceModeBox", "deinterlace-mode", P::DeinterlaceMode, Restart,
     N_("How two half pictures become one. Auto works like X. Yadif keeps more detail but needs more processor time."),
     N_("Deinterlace mode"), 0, nullptr, "blend"},
    {"arLine", "aspect-ratio", P::AspectRatio, Restart,
     N_("Stretches every video to this shape, for example 16:9 or 4:3. Leave it empty to keep the shape of each video."),
     nullptr, 0, nullptr, "4:3"},
    {"snapshotsDirectory", "snapshot-path", P::SnapshotFolder, Save,
     N_("The folder for pictures saved from a video. It must exist. When empty, the folder of the system for screenshots or pictures is used."),
     nullptr, 0, nullptr, "D:\\Snapshots"},
    {"snapshotsPrefix", "snapshot-prefix", P::SnapshotPrefix, Save,
     N_("The beginning of the file name of a saved picture."), nullptr, 0, nullptr, "film-"},
    {"snapshotsSequentialNumbering", "snapshot-sequential", P::SnapshotNumbers, Save,
     N_("Numbers the saved pictures. When off, their names have the date and time.")},
    {"snapshotsFormat", "snapshot-format", P::SnapshotFormat, Save,
     N_("PNG and TIFF keep every detail. JPG makes smaller files but loses a little.")},
    };
    return table;
}

const std::vector<SettingInfo> &subtitlesTable()
{
    static const std::vector<SettingInfo> table {
    previewSwitch,
    {"OSDBox", "osd", P::OsdMessages, Save,
     N_("Writes the title and messages of the video engine over the picture. The player also has hints of its own, see Interface.")},
    {"OSDTitleBox", "video-title-show", P::OsdTitle, Restart,
     N_("Shows the title over the picture for a few seconds when a video starts. This needs the on-screen display above.")},
    {"OSDTitlePos", "video-title-position", P::OsdPosition, Restart,
     N_("Where the title appears."), N_("Title position"), 0, nullptr, "5"},
    {"spuActiveBox", "spu", P::SubtitlesOn, Restart,
     N_("Shows the subtitles of a video. When off, there are none, even if the file has them.")},
    {"preferredLanguage", "sub-language", P::None, Restart,
     N_("The language of the subtitles that are chosen first when there are several. Write codes separated by commas, for example en, ru.")},
    {"encoding", "subsdec-encoding", P::None, Next,
     N_("How old subtitle files store their letters. Change it when you see wrong letters. Files in UTF-8 are recognized without it.")},
    {"font", "freetype-font", P::SubtitleFont, Restart,
     N_("The font of subtitles that do not bring one of their own."), nullptr, 0, nullptr, "Courier New"},
    {"fontSize", "sub-text-scale", P::SubtitleSize, Save,
     N_("The size of the text, where 100% is the usual size."), nullptr, 0, nullptr, "160"},
    {"fontColor", "freetype-color", P::SubtitleColor, Save,
     N_("The color of the text, unless the subtitles have their own."), N_("Font color"), 0, nullptr, "16776960"},
    {"effect", "freetype-outline-thickness", P::SubtitleOutline, Save,
     N_("The width of the line around the letters. It keeps them readable on a bright picture."), nullptr, 0, "0"},
    {"outlineColor", "freetype-outline-color", P::SubtitleOutlineColor, Restart,
     N_("The color of the line around the letters."), N_("Outline color"), 0, nullptr, "12582912"},
    {"shadowCheck", nullptr, P::SubtitleShadow, Restart,
     N_("Puts a soft shadow behind the letters."), nullptr, 1},
    {"backgroundCheck", nullptr, P::SubtitleBackground, Save,
     N_("Puts a dark box behind the text. The box covers a part of the picture.")},
    {"subsPosition", "sub-margin", P::SubtitlePosition, Restart,
     N_("Moves the subtitles up by this many pixels. A number below zero moves them down."), nullptr, 0, nullptr, "300"},
    {"secondarySubsAlignment", "secondary-sub-alignment", P::SecondSubtitlesPlace, Restart,
     N_("Where the second subtitles appear when you show two at once. Unset keeps their usual place."),
     N_("Position of the second subtitles"), 0, nullptr, "4"},
    {"secondarySubsPosition", "secondary-sub-margin", P::SecondSubtitlesOffset, Restart,
     N_("Moves the second subtitles up by this many pixels, so that they do not cover the first."),
     N_("Offset of the second subtitles"), 0, nullptr, "400"},
    };
    return table;
}

const std::vector<SettingInfo> &inputTable()
{
    static const std::vector<SettingInfo> table {
    previewSwitch,
    {"hwAccelModule", "dec-dev", P::None, Restart,
     N_("The graphics card decodes the video, which saves processor time and energy. Turn it off if the picture is broken.")},
    {"PostProcLevel", "postproc-q", P::PostProcessing, Next,
     N_("How much the Postproc filter smooths the blocks in old, strongly compressed videos. It works only while this filter is turned on in the list of all settings."),
     nullptr, 0, "0"},
    {"loopFilterBox", "avcodec-skiploopfilter", P::LoopFilter, Next,
     N_("Leaves out the step that smooths the edges of blocks. This helps a slow computer, but the picture gets rougher."),
     nullptr, 0, nullptr, "4"},
    {"presetBox", "sout-x264-preset", P::None, Save,
     N_("Used when you convert to H.264. Faster presets finish sooner, but the file gets larger or looks worse."),
     N_("x264 preset")},
    {"tuneBox", "sout-x264-tune", P::None, Save,
     N_("Used when you convert to H.264. Fits the encoder to a kind of video, such as film or animation."),
     N_("x264 tuning")},
    {"profileBox", "sout-x264-profile", P::None, Save,
     N_("Used when you convert to H.264. Old devices may play only the simpler profiles, such as baseline."),
     N_("x264 profile")},
    {"levelBox", "sout-x264-level", P::None, Save,
     N_("Used when you convert to H.264. The level tells which devices can play the file. With 0 the encoder chooses it."),
     N_("x264 level")},
    {"DVDDevice", "dvd", P::None, Save,
     N_("The drive that is offered when you open a disc.")},
    {"recordPath", "input-record-path", P::None, Next,
     N_("The folder for recordings. When empty, they go to your video or music folder.")},
    {"mkvPreloadBox", "mkv-preload-local-dir", P::None, Next,
     N_("Some MKV videos continue in other files. The player looks for these parts in the same folder.")},
    {"AviRepair", "avi-index", P::None, Next,
     N_("What to do with an AVI file that you cannot jump in. Fixing builds the missing index in memory and does not change the file.")},
    {"cachingCombo", nullptr, P::None, Next,
     N_("How much is read before playback starts. More helps with a slow network or disc, less makes the player react faster."),
     nullptr, 3},
    {"proxy", "http-proxy", P::None, Next,
     N_("The proxy server for web addresses. Leave it empty to connect without one.")},
    {"live555TransportRTSP_TCPRadio", "rtsp-tcp", P::None, Next,
     N_("How cameras and other RTSP addresses send their video. TCP loses nothing on the way, UDP has less delay."),
     N_("Live555 stream transport")},
    };
    return table;
}

const std::vector<SettingInfo> &hotkeysTable()
{
    static const std::vector<SettingInfo> table {
    previewSwitch,
    {"hotkeyTable", nullptr, P::None, Restart,
     N_("Double-click a key to change it. Global keys work while you are in another program too."), N_("Hotkeys")},
    {"hotkeys-y-wheel-mode", "hotkeys-y-wheel-mode", P::WheelVertical, Restart,
     N_("What turning the mouse wheel over a video does."), nullptr, 0, nullptr, "2"},
    {"hotkeys-x-wheel-mode", "hotkeys-x-wheel-mode", P::WheelHorizontal, Restart,
     N_("What tilting the mouse wheel or swiping sideways on a touchpad does over a video."), nullptr, 0, nullptr, "0"},
    {"qt-disable-volume-keys", "qt-disable-volume-keys", P::None, Save,
     N_("The volume keys of the keyboard always change the volume of the system. When off, they change the volume of the player while you are in its window.")},
    };
    return table;
}

}

const std::vector<SettingInfo> &settingsTable(SettingsPage page)
{
    switch (page)
    {
    case SettingsPage::Audio:     return audioTable();
    case SettingsPage::Video:     return videoTable();
    case SettingsPage::Subtitles: return subtitlesTable();
    case SettingsPage::Input:     return inputTable();
    case SettingsPage::Hotkeys:   return hotkeysTable();
    default:                      return interfaceTable();
    }
}

}
