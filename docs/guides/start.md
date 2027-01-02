# Start here

Lux plays video in your web page or your app. It draws its own controls, so they look the same everywhere, and a theme
changes the whole look.

To see it first, open the [demo](https://lux.cat/demo/): it plays real films, and you can change the theme and the
settings while they play.

## Put it on a page

Lux is not on npm yet, so you [build it from source](web.md) once. Your page then needs one element and one call:

```html
<lux-player id="player" controls></lux-player>
<script type="module">
  import { embed } from "./embed.mjs";

  const player = await embed({
    element: document.querySelector("#player"),
    source: "https://media.lux.cat/samples/golden-gate/master.m3u8",
    engineUrl: new URL("./engine/lux_web_bindings.mjs", location.href).href,
  });
</script>
```

[The web guide](web.md) gives you `embed.mjs`, the import map the page needs and the folder to serve.

## What do you want to do?

| I want to | Read |
|---|---|
| Play a film on my page | [The web](web.md) |
| Use it in React, Vue or Angular | [Frameworks](frameworks.md) |
| Play, pause and seek from my code | [Control the player from your code](control-the-player-from-code.md) |
| Change how it looks | [Change the theme](change-the-theme.md), then [design your own](designing-a-theme.md) |
| Add subtitles | [Add subtitles](add-subtitles.md) |
| Play a live stream | [Live streaming](live-streaming.md) |
| Show ads | [Ads](ads.md) |
| Protect my films | [DRM](drm.md) |
| Know what viewers will see | [How the player behaves](player-behaviour.md) |
| Fix something | [Troubleshooting](troubleshooting.md) |

## Where it runs today

The web player and the desktop player for macOS and Linux play today. The apps for phones, tablets and televisions are
in development. [Compatibility](../compatibility.md) lists every platform and how it is tested.
