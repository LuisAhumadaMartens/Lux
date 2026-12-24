# Android Compose renderer

`cat.lux:lux-compose` draws the [headless UI state machine](ui.md) with Jetpack Compose. It reads the sections that
[`LuxUi`](android-sdk.md#ui-projection) publishes and sends intents back, so it decides no behaviour: which controls
exist, when the chrome hides and where focus goes are the answers of the state machine.

## Using it

```kotlin
val player = LuxPlayer()
val ui = LuxUi(player, LuxUiLayout.Mobile)

setContent {
    LuxPlayerView(ui, onSurface = { surface -> attach(surface) })
}
```

`attach` stands for whatever hands the surface to the video output. An application that uses Android Views adds a
`LuxPlayerComposeView` and sets its `ui`.

| Entry point | Draws |
|-------------|-------|
| `LuxPlayerView(ui, modifier, tokens, onSurface)` | The video surface, when `onSurface` is set, with the controls over it |
| `LuxPlayerChrome(state, modifier, tokens)` | The controls alone, from a `LuxChromeState` |
| `LuxVideoSurface(onSurface, modifier)` | A `SurfaceView`, reporting its `Surface` and then `null` when it goes away |

The layout class of the `LuxUi` selects the token density and the input behaviour. The application calls `close()` on
the `LuxUi` and the player, and handles host effects, such as a fullscreen request, through `ui.listener` or
`ui.effects`.

## What it draws

- The seek bar with the buffered ranges and the ad markers, and the time or the distance from the live edge.
- The play, mute, volume, live, settings and full screen controls, and custom controls. A phone layout leaves the
  volume slider out, because the device has volume keys.
- The settings menu with its submenus.
- The spinner, the error message, and during an ad break the pod position, the countdown and the ad controls.
- A live region that speaks the announcements of the state machine.

## Tokens

Every colour, size, radius, font size and duration comes from the generated
[design tokens](../reference/design-tokens.md). Pass `tokens` to restyle the renderer:

```kotlin
val overrides = Overrides().apply { lux_token_player_sseekbar_splayed = brandColour }
LuxPlayerView(ui, tokens = luxTokens(LuxUiLayout.Mobile, overrides))
```

`python3 tools/android/check_compose.py` rejects a literal colour or size in the module, and a UI string of the
catalogue that the renderer cannot resolve. The `tools/android` tests run it in CI.

The module uses Compose foundation and no Material components, because a Material theme would be a second source of
colours and sizes. Icons and strings are the generated Android resources.

## Input

Hardware keys, a TV remote and media keys reach the state machine under the key names of its
[keyboard map](ui.md), so Android has no shortcut table of its own. The machine owns the focus target; the renderer
draws a ring around it once a key has been used, and always in the TV layout. A tap on the picture shows or hides the
controls. While touch exploration, such as TalkBack, is on, the controls are shown again whenever they hide.

The system back action closes an open menu. In the TV layout it also goes to the state machine while the controls
show, which hides them and then asks the application to leave.

## Redraws

The position moves on every frame and is read only while drawing the seek bar and while deriving the time text, which
changes once a second. `compose/compose-stability.conf` tells the Compose compiler that the view model types of
`:core` are stable, so a control whose values did not change is not composed again.

## Not covered yet

Caption drawing, the statistics overlay, theme sections and layouts, cue markers and the obstruction registry for ad
providers.
