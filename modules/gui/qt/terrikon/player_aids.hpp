/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_PLAYER_AIDS_HPP
#define TERRIKON_PLAYER_AIDS_HPP

#include <vlc_common.h>

namespace terrikon {
struct PlayerAid
{
    const char *property;
    const char *option;
    const char *name;
    const char *description = nullptr;
    bool library = false;
    bool defaultEnabled = true;
};

inline constexpr PlayerAid playerAids[] = {
    {"holdSpeed", "qt-hold-speed", N_("Hold the video to play at double speed")},
    {"edgeSeek", "qt-edge-double-click-seek", N_("Double-click the video edge to seek")},
    {"edgeQueue", "qt-edge-queue-buttons", N_("Previous and next buttons at the video edges")},
    {"nextCard", "qt-next-video-card", N_("Show the next video card at the end")},
    {"playbackHints", "qt-playback-hints", N_("Show hints for playback actions")},
    {"seekHints", "qt-seek-hints", N_("Show jump distance when seeking")},
    {"middleScroll", "qt-middle-button-scroll", N_("Scroll lists with the middle mouse button")},
    {"chapterSkip", "qt-chapter-skip-card", N_("Suggest skipping marked chapters")},
    {"escapeBack", "qt-escape-back-to-library", N_("Leave the player with Escape")},
    {"folderDropChooser", "qt-folder-drop-chooser", N_("Ask what to do with dropped folders"),
     N_("Offer to open dropped folders in the media library instead of playing them directly."), true},
    {"rememberAudioTracks", "qt-remember-audio-tracks", N_("Remember audio tracks and gains by name"),
     N_("Use the saved mix for new media with matching tracks. Changing this does not affect the current mix."), true},
    {"autoLocalLyrics", "qt-auto-local-lyrics", N_("Load local and saved lyrics automatically"),
     N_("Look for an LRC file next to the media or in saved lyrics. Manual lyric loading still works."), true},
    {"autoplayPolicy", "qt-autoplay-policy", N_("Use Terrikon end-of-playback controls"),
     N_("Hold the last frame at the end and allow the play queue Autoplay switch. Disable to use VLC's normal end-of-playback behavior."), true},
    {"lastPlaybackMarker", "qt-last-playback-marker", N_("Show the last playback position on the time bar"),
     N_("Show a clickable marker for where you stopped. This does not change automatic resume."), true},
    {"visualizerAnalysis", "qt-visualizer-audio-analysis", N_("Analyze audio for the visualizer"),
     N_("Turn off audio analysis without changing the sound or hiding its cover art."), true},
    {"slowWaveforms", "qt-waveforms-slow-files", N_("Generate waveforms for large network files"),
     N_("May read the entire file over the network and slow down playback. Cached waveforms are still shown when disabled."), true, false},
    {"hoverVideoPreviews", "qt-hover-video-previews", N_("Preview videos when hovering in the library"),
     N_("Play a small preview in a video tile. Disabling it does not affect seek thumbnails or normal playback."), true},
};

inline constexpr char volumeStepCap[] = "terrikon-volume-step-cap";
}

#endif
