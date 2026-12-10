# Player surface previews

Classic preserves the original VLC/Terrikon appearance. Mono uses solid
neutral fills. Both are rendered from the shared QML surfaces with
`test/terrikon/check_player_surfaces.sh <output-directory>`.

Frosted, Fluid and Layered reuse the music view's already blurred artwork
as a single bounded texture. Frosted retains more of the cover colour.
Fluid adds directional light and bends the sample at the rounded rim,
not under the content. Layered uses a nearly opaque, subtly tinted fill
and a restrained outline. These are application materials, not native
window effects: only player popovers sample the texture, never the desktop
or a video frame. Editing sheets and HUD notices remain opaque in all
three materials. Without an eligible backdrop or shader support, the
surface uses the corresponding opaque palette.

Select a preset in Advanced Preferences or pass
`--qt-player-surface-preset={classic,mono,frosted,fluid,layered}` using one
value (for example, `--qt-player-surface-preset=fluid`).

`test/terrikon/check_player_frosted.sh <output-directory>` exercises all
three materials on a displayless Vulkan target with a synthetic scene.
It checks scene alignment, white-background contrast, Fluid refraction and
fallback. The PNGs show the actual surfaces, not full playback.
The script also checks their opaque colors with Qt Quick software rendering.

## Appearance preferences

In Main Preferences, open Interface → Appearance. The player material,
transparency level and blur preview while the Interface panel is visible.
Save applies the values through the existing VLC options. Cancel discards
the preview. Reduce player transparency makes the player surfaces opaque
without resetting the material or transparency level. It does not change
the separate window/desktop transparency settings.

`test/terrikon/check_player_appearance.sh <meson-build> <output-directory>`
opens the packaged Qt preferences under the offscreen backend, exercises
the preview and Cancel, and reopens the player in a new process after
Save. Its two screenshots are the actual Appearance settings, not a
mock-up.

Accent color uses the same preview and Save. Pick Monochrome, Terrikon
orange, the system accent, or a custom color. System, Day and Night keep
their own backgrounds; the shared palette adjusts text and link contrast
for the selected accent. The color picker keeps changes only when accepted.
