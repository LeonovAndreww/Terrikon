# Player styles

A player style sets the look of the panels, menus and notices drawn over the
player: their material (solid, see-through or glass), colors, rim and corners.
Each style is one JSON file. The file name, without `.json`, is the style id
(`a-z`, `0-9`, `-`, `_`), as used by the `--qt-player-surface-preset` option.

- Built-in styles are the files in this folder, compiled into the Qt
  resources under `:/surface-styles`. The build lists the folder itself, so
  adding a style is adding its file here: no code, no list to update.
- User styles live in the `player-styles` folder of the profile
  (`~/.local/share/terrikon/player-styles` on Linux, `%APPDATA%\terrikon\player-styles`
  on Windows). Preferences > Interface > Appearance creates, imports, exports
  and deletes them; files edited by hand are picked up while the player runs.

JSON was chosen because Qt reads it without another dependency, it is the
format people already share and edit, and its types (numbers, booleans,
`null`) map directly onto the parameters below.

## Format, version 1

```json
{
    "schema": 1,
    "name": { "en": "Graphite Glass", "ru": "Графитовое стекло" },
    "description": "Optional, shown as a tooltip.",
    "base": "fluid",
    "surface": { "color": "#1c1c1e", "outline": 0.28, "radius": 22, "compactRadius": 18 },
    "notice": { "color": "#1c1c1e" },
    "glass": { "tint": "#161618", "tintOpacity": 0.64, "band": 20, "displacement": 10, "highlight": 0.22 },
    "text": { "primary": "#ffffff", "secondary": "#dcdcdc" },
    "options": { "fill": 0.12, "hover": 0.22 },
    "sheets": "system"
}
```

| Key | Meaning |
|---|---|
| `schema` | Required. Format version; a file with a newer version is refused with a message. |
| `name` | Required. A text, or texts by language (`en` is required, then e.g. `ru`). Not inherited. |
| `base` | Style to take missing values from. Defaults to `classic`, which is complete. Chains are allowed, loops are refused. |
| `order` | Position of a built-in style in the list. |
| `surface.color` | Panel color, `#rrggbb`. Also the opaque fallback of glass. |
| `surface.followsOpacity` | `true`: the panels let the picture through as set by the player opacity settings (Classic). |
| `surface.outline` | Opacity (0–1) of the white rim. |
| `surface.radius`, `surface.compactRadius` | Corner radius of panels and of compact panels, in logical pixels (0–32). |
| `notice.color` | Background of notices over the video. |
| `glass` | The blurred material, or `null` for none. `tint` and `tintOpacity` color the blurred picture; `band` (0–40) and `displacement` (0–20) shape the refraction along the edge; `highlight` (0–1) is the light on the edge. |
| `text.primary`, `text.secondary` | Text colors. |
| `options.fill`, `options.hover` | Opacity (0–1) of option chips, at rest and under the pointer. |
| `sheets` | `system`: editing sheets follow the color scheme; `neutral`: plain grey sheets (Mono). |

Objects are merged key by key with the base, so a style can change a single
value: `{"schema": 1, "name": "Rounder", "base": "fluid", "surface": {"radius": 24}}`.

## Checks

A file is refused, with a message naming it, in the Appearance preferences
and the messages log, when it is not valid JSON, has an unknown or misspelt
key, a value of the wrong type or out of range, a missing base, or text whose
contrast is below 4.5:1 on its panel, notice or glass (over white, the worst
case). The other styles keep working, and a player set to a refused or
missing style uses Classic until the file is fixed.

"Reduce player transparency" and the transparency amount apply to every
style: glass and see-through panels fade to their opaque `surface.color`.
