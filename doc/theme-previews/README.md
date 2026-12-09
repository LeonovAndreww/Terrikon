# Player surface previews

Classic and Mono are rendered from the shared QML surfaces with
`test/terrikon/check_player_surfaces.sh <output-directory>`.

Frosted reuses the music view's blurred artwork as a single bounded texture.
Only the player menu backgrounds sample it. The roles provide the tint and rim;
they also provide an opaque material for software rendering, video/native
surfaces, and music without an eligible artwork background. Select Frosted in
Advanced Preferences or pass `--qt-player-surface-preset=frosted`.

`test/terrikon/check_player_frosted.sh <output-directory>` uses a displayless
Vulkan target with a synthetic background and checks the production material,
scene alignment, contrast, and fallback. Its PNGs are fixture captures rather
than screenshots of full playback. A software Qt Quick check is included.
