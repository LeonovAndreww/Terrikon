# Settings preview

## The panel in Preferences

`SettingsPreviewPanel` explains the setting under the pointer or the keyboard
focus: two pictures (without and with it), its name, a short text, whether a
restart is needed, and a button that puts back the default of this setting
only. `SettingsSplit` places it on the right, below the settings in a narrow
window, or folds it behind a button in a very small one. The checkbox above
the settings (`qt-settings-preview`) removes it on all pages.

One row in `dialogs/preferences/settings_table.cpp` describes one setting: the
object name of its control, its VLC option, the picture, the text. There is one
table for each page. `SettingPicture::None` is for settings about words, files
or addresses, where a picture would explain nothing. The drawings are in
`settings_pictures.cpp` and, for sound, video, snapshots and the mouse wheel,
in `settings_media_pictures.cpp`; the player panel uses `SurfaceStylePreview`
with the real style, and the colour scheme, the scale, the audio bars, the
subtitles and the title over the video use the model described below. What
other settings on the page add to a picture comes from
`SPrefsPanel::pictureContext()`. Pictures are still, so there is
no motion to reduce.

What the controls hold is a draft, also after a reset to the default. Values
that are not VLC options are written by `DraftSettings` on Save. Save goes
through all views of the dialog, so a page writes only the controls that were
changed (`ConfigControl::applyChanges()`, `SPrefsPanel::edited()`).
`MainCtx::setWindowLookPreview()` shows the transparency on the real window
meanwhile.

A change made with the signals of the control blocked does not reach the
panel; call `SettingsPageModel::notifyChanged()` after it.

`test/terrikon/check_settings_page.sh /path/to/build` runs the real dialog on
stand-ins for the player and the configuration store. It checks that each
control has a row, a text, a working reset and two different pictures or none,
and what Save and Cancel leave behind on every page. With `--shots FOLDER` it saves pictures of the page.

## The model

This is a C++ model. A presentation can obtain it
lazily from `PrefsDialog::settingsPreviewModel()`, take two copies of the
relevant control values (saved and draft), and call `request(before, after)`.
Read `result()` after `changed()` and show a comparison only when both images
are present. The result distinguishes actual VLC CPU filters, illustrations,
and errors. Do not turn a missing filter into a no-op preview.

Do not change a setting to build a draft. In particular, calling
`MainCtx::setPlayerAppearancePreview`, a player's filter setter,
`SubtitleStyle`, or constructing a library `VideoPreview` is not part of the
preview path. The renderer opens no media, starts no decoder or audio output,
and never writes configuration or media-library state.

The Qt setting **Visual previews in settings** is a normal saved VLC option
under **All, by module → Interface → Main interfaces → Qt**.
`--no-qt-settings-preview` overrides it at launch. A disabled model schedules
no new work and clears previous images. The future presentation can call
`setEnabled()` for a draft toggle or `cancel()` on panel close; only the
newest request can publish. Each renderer is opt-in at its call site.
No preview is created merely by starting Terrikon or opening Preferences.

## Actual CPU video filters

`VideoFilterPreview` accepts Off or one of these controls per side:

| Effect | VLC preference keys |
| --- | --- |
| Image adjust | `brightness`, `contrast`, `hue`, `saturation`, `gamma` |
| Invert | `invert` in the `video-filter` chain |
| Sepia | `sepia` in `video-filter`, `sepia-intensity` |

The normal VLC filter module processes a generated, SDR 8-bit I420 frame.
The comparison displays the result in a QImage using the sample's known
limited-range BT.601 matrix, with no converter or GPU plugin dependency. It
does not promise colour matching HDR, hardware surfaces or the current
video output. It does not preview whole
chains, orientation, frame history, hardware controls or driver behaviour.

Run `test/terrikon/check_settings_preview.sh /path/to/meson-build` with Qt
development tools and the listed filters. It checks
the real filters, a software Qt Quick window, the missing-module case,
disable/cancel and latest-request delivery without the full Qt VLC UI.

## Illustrations using the same sample frame

These pairs use Qt's image painter and are explicitly marked
`Fidelity::Illustrative`. A caller supplies translated sample text and
resolved draft values. The model does not read the live palette or fonts
from a player, and it neither previews nor applies a preference implicitly.

| Area | Preference inputs | What the sample shows |
| --- | --- | --- |
| Plain-text subtitles | `spu`, `sub-text-scale`, `sub-margin`, `freetype-font`, `freetype-color`, `freetype-outline-thickness`, `freetype-outline-color`/`-opacity`, `freetype-background-color`/`-opacity`, `freetype-shadow-color`/`-opacity` | A single cue with approximate size, position, stroke, shadow and box. Treat subtitle pixel measurements as an example, not FreeType/ASS output. `freetype-rel-fontsize` is obsolete upstream, not another scale control. |
| OSD media title | `osd`, `video-title-show`, `video-title-position`, zero vs positive `video-title-timeout` | A sample title at the requested anchor. Use `OsdSettingsPreview::alignmentFromVlc()` rather than casting the bit flags. Duration, transitions and other OSD widgets are not simulated. |
| Interface colours and scale | `MainWindow/color-scheme-index`, `qt-accent-color`, saved `MainWindow/interface-scale` (or explicit startup `qt-interface-scale`) | A toolbar, a sample video and two controls at the draft scale. The caller supplies a resolved draft palette; no system theme changes, real widgets or OS/DPI predictions. |
| Terrikon audio **Bars**, not audio output | Off/Bars in `Terrikon/visualizer-style` or `Terrikon/visualizer-style-video`; peak markers through `Visualizer/echoes`; explicit resolved colours | A still with the actual Bars layout on synthetic bands. No audio is opened; gradient, cover-derived colours and live motion are not simulated. |

## Not implemented here

- Other video filters, whole-chain interactions, scaling/deinterlacing
  over time, HDR, hardware acceleration, output/render drivers, fullscreen
  or monitor geometry. A future stateless CPU filter can be allowlisted
  with its actual capability; an arbitrary filter name is not a draft.
- Subtitle language, decoding/encoding, track selection, bitmap overlays,
  embedded ASS styling, secondary subtitles and cue timing. These need
  source media or a real subtitle renderer that is not used by this model.
- Surface preset, blur, window opacity and desktop composition as live
  effects. Existing `SurfaceStylePreview::render()` already provides an
  illustrative swatch for `qt-player-surface-preset`,
  `qt-player-transparency` and `qt-player-reduce-transparency` on the GUI
  thread. The panel in Preferences uses it.
- Audio device, volume, equalizer and VLC `audio-visual` modules. A frame
  cannot demonstrate sound. Terrikon's Ring, Wave, Hills, Mirror and Line
  are not previewed; only Bars has shared sample geometry. The real Bars
  scene-graph renderer still takes its bands from the existing audio tap.
- Network, history, updates, shortcuts, launch/account/device availability,
  and other preferences without a useful visual effect on a sample frame.

Save, Cancel and Reset should still use the owning preferences adapter.
Closing a preview UI should call `cancel()` or destroy its private model.
