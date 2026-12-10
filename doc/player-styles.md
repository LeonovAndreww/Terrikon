# Terrikon player styles

Appearance has two independent settings: the app palette and the material
used by playback surfaces. A style can be previewed before saving Preferences.
Creating, importing or deleting a style changes the profile's style collection
immediately; Cancel in Preferences only cancels the active selection. You can
reduce transparency without changing style.

Built-in styles are declared in the versioned Qt resource
`modules/gui/qt/style/presets/player-styles.json`. A new entry requires no
C++ or QML changes. The player's default material ID remains `classic`.
Use the **Manage styles…** menu in Appearance for profile styles. Each lives
in the `player-styles` directory under VLC's user-data directory (for example,
`$XDG_DATA_HOME/vlc/player-styles` on Linux). Export produces a standalone
document containing resolved values; the recipient does not need its base.

A standalone document for the profile or import:

```json
{
  "version": 1,
  "id": "my-slate",
  "name": "My slate",
  "extends": "frosted",
  "surface": {
    "fallback": "#181d25",
    "radius": 12
  }
}
```

The ID is stable and lowercase (letters, digits, and hyphens); importing
assigns a new ID so it cannot replace an installed style. `extends` is
optional and defaults to `classic`. Unspecified parameters inherit their
base values. Import a base first if a hand-authored document depends on it.
A style can only be deleted after styles based on it have been removed.
Version 1 supports the following surface keys:

| Key | Value |
| --- | --- |
| `mode` | `classic`, `mono` or `glass` |
| `tint` | Normalized `[R, G, B, A]` |
| `fallback` | Opaque `#RRGGBB` |
| `rim` | 0–1 |
| `band` | 0–24 logical pixels |
| `displacement` | 0–12 logical pixels |
| `specular` | 0–0.2 |
| `radius` | 2–32 logical pixels |

The tint and fallback are checked against the fixed text colors. The glass
case includes a fully white backdrop; the decorative bevel has no text
role. The software renderer and Reduce Transparency use the opaque
fallback. Invalid files are skipped individually and listed in Appearance;
if the active selection is invalid or missing, Classic is used.
