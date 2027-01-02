# Change the theme

A theme changes the whole look of the player: the bar, the buttons, the menus, and how they move. Lux includes 17. See
them all at the same moment with **Inspect themes** in the [demo](https://lux.cat/demo/).

```js
player.setAppSetting("ui.theme.id", "cat.lux.theme.comet");
```

`player` is the one that `embed` returns in [the web guide](web.md). The change shows at once, and the film keeps
playing.

## The themes

Every name below follows `cat.lux.theme.` in lower case: Comet is `cat.lux.theme.comet`.

- **Two rows, the bar above the buttons:** Dawn, Eclipse, Aurora, Daylight, Spectrum, Twilight, Horizon
- **One row:** Comet, Glimmer, Lumen, Haze, Meridian
- **The bar on the edge of the picture:** Laser, Beam
- **On a sheet of glass:** Lantern, Opal, Firefly

## Options

A theme can offer choices of its own. All 17 offer these two:

| Option | Values | What it changes |
|---|---|---|
| `controls` | `theme`, `always` | Hide the controls as the theme says, or keep them on screen |
| `fill` | `theme`, `ambient` | Fill the space around the film as the theme says, or with light from the film |

Write each one as `name=value`:

```js
player.setAppSetting("ui.theme.options", ["controls=always", "fill=ambient"]);
```

A theme ignores an option it does not have, so the list can stay when the theme changes.

## Your own

[Design your own theme](designing-a-theme.md) starts from one of these and changes it step by step.
