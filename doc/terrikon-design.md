# Terrikon player design system

The interface palette stays in `VLC.Style` (`SystemPalette` and `ColorContext`).
Player chrome uses semantic surface roles instead of defining materials in
each panel. A preset should change a role once, not restyle its consumers.

## Stage 1: shared surfaces

`VLCStyle.playerSurfaces` binds scale and the existing panel and overlay
settings. `PlayerSurface` handles the panel and editing-sheet roles. The
notification and seek-hint roles use the same token source, as do popup
motion timings. Accent and foreground colours outside these roles still
come from the existing palette. Defaults and settings are unchanged.

The covered UI is the audio, track, bookmark, visualizer and lyrics
popovers, the clip editing sheet and the player overlays. Other surfaces
are not converted or visually changed by this stage.

[Bright frame](theme-previews/surfaces-bright.png) ·
[Dark frame](theme-previews/surfaces-dark.png). These are software-rendered
fixtures using the actual production QML roles, not a player session.
Run `bash test/terrikon/check_player_surfaces.sh /tmp/terrikon-previews`
with Qt 6 Quick development files to reproduce them.

## Next stages

1. Add a flat Mono preset and a frosted preset. Test the opaque fallback
   and minimum foreground contrast on bright and dark media.
2. Add a small reflective glass role and a quiet window foundation. Keep
   blur away from persistent text-heavy content, and do not stack it.
3. Add live appearance settings with validated overrides layered over
   the selected preset and a reset that leaves playback settings alone.

Material references: [Apple materials](https://developer.apple.com/design/human-interface-guidelines/materials),
[Samsung visual depth](https://developer.samsung.com/one-ui/structure/visual-depth.html),
and [Windows materials](https://learn.microsoft.com/en-us/windows/apps/design/signature-experiences/materials).
