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
