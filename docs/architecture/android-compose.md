# Android Compose renderer

`cat.lux:lux-compose` draws the [headless UI state machine](ui.md) with Jetpack Compose. It reads the sections that
[`LuxUi`](android-sdk.md#ui-projection) publishes and sends intents back, so it decides no behaviour: which controls
exist, when the chrome hides and where focus goes are the answers of the state machine.

## Using it

```kotlin
val player = LuxPlayer()
val ui = LuxUi(player, LuxUiLayout.Mobile, drawsThemeLayout = true)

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

The layout class of the `LuxUi` selects the token density, the input behaviour and the
[layout of the theme](#theme-layouts). `LuxPlayerView(ui, title, ...)` and `LuxPlayerChrome(state, title, ...)`
take the text of the `title` item of a layout, and a layout draws no title without it. `LuxPlayerComposeView` has a
`title` property. The application calls `close()` on the `LuxUi` and the player, and handles host effects, such as a
fullscreen request, through `ui.listener` or `ui.effects`.

## Picture-in-picture

`LuxPlayerView` follows the picture-in-picture mode of its activity and reports it to the `LuxUi`, so the controls go
while the window is small and come back afterwards, with the menu that was open
([ADR-0040](../adr/0040-fullscreen-and-picture-in-picture.md)). If the player was in full screen before, leaving
picture-in-picture produces a fullscreen request among the host effects. The activity has to be a `ComponentActivity`,
or another `OnPictureInPictureModeChangedProvider`. With any other activity, and with `LuxPlayerChrome` on its own, the
application calls `LuxUi.notifyPresentation` itself. [`lux-session`](android-media-session.md#picture-in-picture)
enters the mode.

The view queues activity callbacks on the main thread, so an activity that already forwards the mode can do so
before or after calling `super`. Once the activity has reported the transition, the queued report leaves the
current presentation in place, including any restored fullscreen state.

The picture-in-picture window shows the activity itself, so Android needs no second caption track. While
`ui.pip.mirror_captions` is on, which is the default, `LuxPlayerView` keeps drawing the `captions` composable in the
window. With it off, the captions leave with the controls. Lux reads the setting when picture-in-picture starts. Draw
captions relative to the size of the view, so that they stay in proportion in the small window.

## What it draws

- The seek bar with the buffered ranges and the ad markers, and the time or the distance from the live edge.
- The play, mute, volume, live, settings and full screen controls, and custom controls. A phone layout leaves the
  volume slider out, because the device has volume keys.
- The settings menu with its submenus.
- The spinner, the error message, and during an ad break the pod position, the countdown and the ad controls.
- A live region that speaks the announcements of the state machine.

The controls report reduced motion to the engine when the system animation duration scale is zero.
While the controls are active, host reports preserve that system motion preference and update the other contexts.
When the controls leave the composition, the engine uses the host's motion preference again.
During loading and buffering, TalkBack receives the same indeterminate progress indicator and live region
messages whether the spinner turns or stays still.

## Theme layouts

A theme arranges the controls in a layout for each layout class
([ADR-0069](../adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md), "Layout"), and
`LuxUi.themeLayout` publishes the one in use with every control placed. While it is active the renderer draws it
instead of its own two-row bar:

- The `top` region lies across the top of the player and the `centre` region in the middle. The `bottom` region lies
  across the bottom, with the `edge` region below it, flush with the edge of the player. The ad band stays above them.
- A region draws its rows from top to bottom, and a row draws its items from start to end: the controls of a slot in
  the order given, the progress bar, the time readout, the title and spacers. An item that grows takes the spare
  width of its row. A row, or a region, with nothing to draw takes no room.
- A row of the `centre` region is as wide as its items and stays in the middle. A row with a progress bar takes the
  whole width of the player there, so the progress bar is never drawn without width.
- In the TV layout a progress bar that shares a row is drawn on its own line above the rest of the row. The focus
  graph of the state machine has the seek bar on its own row there, so the up and down keys match what is drawn.
- A TV row that exceeds the player width scrolls horizontally to reveal the focused control. Its controls stay on
  one line so the left and right keys follow the same row as the focus graph.
- Outside the TV layout, a row that exceeds the width can wrap. First a progress bar that shares the row moves to its own
  line above, then the time readout does, and the controls that still do not fit wrap onto further lines. The
  `inline` layout therefore keeps one row on a wide screen and takes two on a narrow phone.
- A phone layout still leaves the volume slider out.

The directional pad needs nothing more: the state machine derives the focus graph from the same rows, and the
renderer draws the ring around its focus target. A live change of `ui.theme.id` publishes the layout of the new
theme and the renderer redraws.

The renderer does not draw the other values of a theme yet. A region that names a surface is drawn over the scrim of
the design tokens, whatever the surface is. The time readout is the elapsed and total time, drawn at the primary
time item, or at the secondary one when the layout has no primary.

Pass `drawsThemeLayout = true` when creating the `LuxUi` to use the theme layout in Compose. With the original
constructor, or with `drawsThemeLayout = false`, the state machine uses slot order and `LuxPlayerChrome` draws the
built-in bar.

`LuxLayoutChromeTest` draws layouts from fixtures and checks where each region and item lies.
`LuxPlayerThemeLayoutTest` attaches the native state machine in the TV layout with an AAC fixture loaded. For each
official theme it walks every control with the directional pad in the order of the focus graph and back, and checks
that the controls are drawn in that order, including in a narrow TV player. On a television it also reads pixels of
the drawn frame: the video shows through the middle, the bottom region is drawn over the scrim, and the focused
control has the focus ring.
`LuxLayoutLinesTest` covers the line breaking on the JVM.

## Picture shape

`MediaCodec` stretches the picture over the whole surface, so the surface has to have the shape of the picture.
`LuxUi.modes` carries the shape the player reports as `pictureAspectRatio`, with `videoFit` beside it
([ADR-0090](../adr/0090-publish-the-shape-of-the-picture-for-renderers-that-do-not-draw-it.md)).
`LuxPlayerView` centres its surface within the player box. `Contain` fits the entire picture inside the box.
`Cover` fills the box and clips the picture at its edges. `Stretch` fills the box with the whole picture.
The surface also fills the box while the picture shape is unknown.

The same placement applies inline, in full screen, and in picture-in-picture. A shape change resizes the surface
without animation. Controls, captions, and tap targets use the player box. Apps that place their own
surface can use `LuxVideoSurface` and supply its layout modifier directly.

## Caption placement

Pass a `captions` composable to `LuxPlayerView` to draw between the video and the controls. It receives the view’s
`LuxCaptionLayoutState`. Pass this to `rememberLuxCaptionOffsets` with the measured home rectangles keyed by stable
cue or region identifiers and the safe rectangle. All rectangles use pixels relative to the chrome viewport.
Apply each returned pixel offset when drawing its group. Supply the
caption document’s avoidance preference and the view’s reduced-motion preference. The chrome measures each
visible surface, including individual items in the transparent ad band, and drops it when it leaves the view.
A group whose home rectangle touches no visible UI keeps a zero offset. When no position in the safe rectangle is
clear, the group moves up or down to where it covers the least UI. A collision moves a group at once, and
any other move waits 100 ms, as [ADR-0087](../adr/0087-move-captions-around-visible-ui.md) specifies.

With standalone `LuxPlayerChrome`, create a `LuxCaptionLayoutState` per view and pass it as `captionLayout`.
A host registers visible badges or decorations in the same Compose layout tree with
`Modifier.luxCaptionObstacle(layout)`.
The built-in Compose caption painter is tracked in #192.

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
[keyboard map](ui.md), so Android has no shortcut table of its own. Fast-forward and rewind are `l` and `j`, so each
press moves two seek steps. The machine owns the focus target; the renderer draws a ring around it once a key has been
used, and always in the TV layout. A tap on the picture shows or hides the controls. While touch exploration, such as
TalkBack, is on, the controls are shown again whenever they hide.

### Double-tap seek

A second tap on the same half of the picture seeks one step: back on the left and forward on the right, in every text
direction. The first tap still shows or hides the controls. The two taps have to be of one kind, finger or pointer,
within the platform's double-tap time and distance. An open menu, an ad break and an error keep the tap.

`LuxPlayerView`, and a `LuxChromeState` from `rememberLuxChromeState`, read two settings of the player at each tap:
`ui.double_tap_seek.enabled`, the preference of the viewer, and `ui.double_tap_seek.devices`, the choice of the
application. A `LuxChromeState` that the application builds itself uses their defaults. A finger matches `touch` on every
device. The rest of the list matches the device, whatever pointer it uses:

| Class | Device |
|-------|--------|
| `tv` | The TV layout of the `LuxUi`, or a television |
| `desktop` | A device that declares itself a PC, such as a Chromebook, or has no touchscreen |
| `tablet` | Any other device whose smallest width is at least 600 dp |
| `phone` | Any other device |

The width is that of the application's window configuration, so a tablet in a narrow split screen counts as a phone.

The system back action closes an open menu. In the TV layout it also hides the controls while they show. Once they
are hidden, the renderer leaves the action to the application.

## Television focus

The player is the only part of the renderer that takes input focus. Buttons and menu rows do not, so hiding the
controls cannot remove the focused view and the media keys keep arriving. Which control has the ring is the focus
target of the state machine.

In the TV layout the renderer asks the machine to focus the controls each time they show with nothing focused. The
machine returns to the control that had focus before they hid. The first time, it takes the play button, which the
renderer waits for while it cannot yet be pressed. A direction or select key focuses a control sooner.

`LuxPlayerTelevisionTest` drives the native state machine with key events. It loads an AAC fixture over loopback
HTTP to check playback and seeking with the directional pad, and play, pause, fast-forward and rewind keys when
the overlay starts hidden. The state machine's traversal tests cover live and ad controls.

## Redraws

The position moves on every frame and is read only while drawing the seek bar and while deriving the time text, which
changes once a second. `compose/compose-stability.conf` tells the Compose compiler that the view model types of
`:core` are stable, so a control whose values did not change is not composed again.

## Not covered yet

Caption drawing, the statistics overlay, the theme sections other than the layout (colours and other tokens,
icons, surfaces, decorations, progress styles, time modes and animations), cue markers and the obstruction registry
for ad providers.
