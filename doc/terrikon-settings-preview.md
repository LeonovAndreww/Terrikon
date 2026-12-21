# Settings preview

This is a C++ model, not a new settings panel. A presentation can obtain it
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
