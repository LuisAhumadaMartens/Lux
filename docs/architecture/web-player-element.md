# The `<lux-player>` element

`<lux-player>` is an autonomous custom element with a Shadow DOM that draws the player controls over a media surface.
It lives in `web/lux_player_element.mjs`, with declarations in `web/lux_player_element.d.mts`, and sits on top of the
core SDK in `web/lux.mjs`. It is a renderer of the headless UI machine, as
[ADR-0051](../adr/0051-drive-the-headless-ui-from-one-shared-driver-and-project-it-over-the-c-abi.md) and
[UI projection](ui-projection.md) describe: it holds no player state and no UI state. When a player is attached it
creates a [`LuxUi`](web-ui-binding.md), draws the sections that the machine publishes, and sends intents back.
Visibility of the controls, the menu, focus, the spinner, the error panel, the announcements and the ad band are all
decisions of the machine. The element name and export name follow ADR-0012; the final export path of the package
depends on the packaging work in #355.

## Using it

```js
import { defineLuxPlayer } from "lux/lux_player_element.mjs";

defineLuxPlayer();
const element = document.querySelector("lux-player");
element.player = luxPlayer;
```

`defineLuxPlayer(name, registry)` is idempotent and does not run on import. Load the generated design token
stylesheet, `antumbra/generated/design-tokens.css`, in the page as well: it styles the element before a player is
attached and when the UI supplies no theme. See [Themes](#themes) for how a theme and the page share the tokens.

The player is a `LuxPlayer` from the SDK, built with a module that includes the UI (`LUX_BUILD_UI`, which the wasm
presets set). Setting `element.player` applies the pending `src`, `autoplay` and `muted` values, subscribes to the
media events and creates the UI. `detachPlayer()` disposes the UI, removes the listeners and leaves the player
running. The element never creates or disposes a player.

| Attribute or property | Behaviour |
| --- | --- |
| `src` | Assigned to `player.src`, which starts a load. Held until a player is attached. |
| `autoplay`, `muted` | Reflect the boolean attributes onto the player. |
| `controls` | Shows the control bar. Without it the surface is bare, and the machine still runs. |
| `page-tokens` | Leaves the `--lux-*` properties to the page, so that values set on `:root` reach the player. |
| `poster` | Shown while the machine's phase is `idle` or `loading`. |
| `lang` | Selects the interface language from the shared UI string catalogue. The requested locale determines direction even when strings fall back to English. Right-to-left locales mirror menus and the control bar. Set `ui.controls.rtl_layout` to `menus-only` to keep the bar left to right. Changing the locale direction creates a new UI. |
| `cueMarkers` | Times in seconds drawn as markers on the seek bar. |
| `statsExtras` | Extra lines for the copied statistics, such as the WASM variant. The overlay does not show them. |
| `labels` | Overrides the shared menu labels for captions, captions off and speed, as well as the statistics panel, the picture-in-picture control and the rotate hint. |
| `fullscreenMode`, `requestFullscreen()`, `exitFullscreen()` | The fullscreen mode in use or about to be used, and the calls that enter and leave it. See Fullscreen and picture-in-picture below. |
| `presentation` | Read-only. Where the player is shown now, with the same values as `presentationresize`. `presentationchange` announces a new value. |
| `videoElement`, `canvasElement` | The media surfaces for an output path to attach to. |
| `adContainer` | The element an ad SDK draws in, above the controls. It takes pointer events only while it has the `data-active` attribute, and while an ad break is active it ends above the ad band and the control bar. See [IMA client-side ads on the web](../guides/ima-ads-web.md). |
| `uiFactory` | The function that creates the UI from the player and `{ layout, rtl, drawsThemeLayout }`. It defaults to `LuxUi.create`. Tests replace it with a fake that serves recorded sections. |
| `ui` | The current UI object, or `null`. |

The player events listed in `FORWARDED_EVENTS` are re-dispatched from the element as `CustomEvent`s with the same
`detail`. Two further events come from the renderer: `uierror` carries `{ error }` when the UI cannot be created or a
call into it fails, and the element keeps working without controls; `uieffect` carries each host effect that the
machine queued, after the element has handled the ones it owns. `presentationresize` follows each fullscreen transition.

`presentationchange` follows each change of `presentation`. `beforeuifocus` comes before the interface moves the
keyboard focus by itself, for example when a menu opens or closes. A page with several players can cancel it to keep
the focus where the visitor left it. Focus that the visitor moves never raises it.

## The layout

The element chooses the layout when it creates the UI.

| Layout | When |
| --- | --- |
| `tv` | `ui.spatial_navigation` is `on`, or it is `auto` and no pointing device is detected (`any-pointer: none`). |
| `mobile` | A coarse primary pointer with no fine pointer available, unless `ui.spatial_navigation` is `on`. |
| `desktop` | Everything else. |

The layout decides what the arrow keys mean inside the machine: on `desktop` and `mobile` they seek and change the
volume while nothing is focused; on `tv` they wake the controls and move focus. The `ui.*` settings are read by the
machine when the UI is created, so a change to them reaches a running element only when it is attached again.
On a touchscreen laptop, completing a touch gesture applies mobile control styling and the theme's tablet density.
Mouse or pen input restores desktop styling. The keyboard mapping stays the same.

On `mobile` and `tv`, the control bar wraps so the buttons and sliders fit inside the player. The inline player
grows in height when the wrapped controls need more space. The mobile player leaves an exposed area of the
playback surface at least as tall as a control button. Tap it to hide or show the controls. Long settings menus
scroll within the player on both layouts. As focus moves, the menu scrolls to keep the highlighted entry in view.

A row applies the [narrow-player thresholds](theme-bundle.md#narrow-players) before fitting its remaining items.
When the row still needs more room, it gives way in this order:

1. The volume slider narrows, down to one target, and the time takes only the width of its text.
2. The progress bar moves to a row of its own above the others. It is never narrower than three targets.
   With the `spacing` of a theme it stays in the row until it would be narrower than one target.
3. The other items wrap onto further rows, in focus order.

The `centre` region is centred horizontally and vertically. When the player is too short to keep it there with room
for a line of captions between it and the other regions, its controls move to the start of the bottom row. When the
regions are too tall for the player, their padding and gaps shrink. The `edge` seek bar sits just above the bottom of
the player, so that its thumb is centred on the track and stays inside the player.

When the `layout` section carries `spacing`, `control_spacing.mjs` computes the distances for the size of the player, its
input and its layout, and the element writes them as CSS lengths. The icons then sit at the margins of the theme, while
the target of a button reaches beyond its icon to `target.minimum` where there is room. No target moves what is drawn.
Neighbours that are closer than their targets meet in the middle of the space between them, both two buttons in a row
and a button and the seek bar above it. When the space between a button and the bar is an odd number of pixels, the bar
gets the larger half. The track gets its place from the layout and not from a transform, so the browser draws it on
whole pixels. A target also ends at the lower edge of the player. A bar above the buttons has
the rest of its target above the track. An `edge` seek bar covers the lower edge of the player instead of sitting above
it, and grows upwards. An ad break keeps the standard distances.

With `spacing`, the pointer area of the seek bar is measured from the drawn track and not from the control's box. It
reaches 14 px above and below the track for a pointer, and 26 px above and 14 px below by touch. A bar between two
rows reaches 12 px above and 16 px below by touch. An `edge` bar reaches 14 px above by pointer, 46 px above by touch,
and ends at the lower edge. A button keeps any part of its own area that the bar's area overlaps. Television and ad
breaks keep the control's box. A finger on the picture beside the bar has its own, larger grab area, described below.

When `spacing` has `captions_px`, `captionPlacement` gives the height of the captions and the largest size of their text.
The element adds a strip of that height along the lower edge to the rectangles that captions avoid. The targets of the
bottom controls no longer count then, only what they draw. The icon of the centre play button counts too.

`centre_play.mjs` draws the centre play button inside the picture surface, so a swipe that starts on it still reaches the
gestures of the picture. It is hidden from assistive technology and takes no focus, because the bar has the same button.

`ad_dots.mjs` draws the round ad marks of a theme with `ui.progress.ad_marks` set to `dot`. It puts them beside the
track, not in it, and cuts the gaps out of the track with a mask, so that the picture shows through them.

`settings_menu.mjs` draws the settings menu in the style that `theme_animations` names. It has the `panel` style: a row
shows its current value and a chevron, a page has a header with a back arrow, and a check marks the choice. The panel
rests over the picture, fills a landscape player below 480 pixels with mouse input, and spans the width of an upright
player. In a landscape player below 480 pixels, a tap opens a full-width panel from the top and leaves 20 pixels of
picture below. The panel has 12-pixel corners, or 10 below 340 pixels. A row is 29
pixels high and a page header 32, both 42 on `mobile` and 1.5 times as high on `tv`, whatever `target.minimum` says.
A tap opens a landscape panel or sheet over the controls and captions below the theme's width cutoff.
The official themes use a cutoff of 800 pixels and an inset of 10 pixels above and below. Full-width touch menus
combine the two insets below the menu.
The panel starts with Quality, then lists Audio, Subtitles and Speed. Picture-in-picture and Mute follow them in a
small player, and Mute alone in an upright one. `menuRowText` gives each row its text: Quality shows "Auto, 1080p" with an HDR
tag, Picture shows "Auto, HDR", and the quality page tags 2160p and 1080p with 4K and HD and shows the resolution that
plays beside Auto. The page starts with the highest resolution. Its data is the `video` member of the menu entries.
While the sound is off, the Mute row says "Unmute", so it is a plain menu item without a checked state. A theme without
a style, or with one that the player does not draw, gets the built-in menu. Under `panel` the panels of plug-ins keep the
built-in menu too.

`menu_sheet.mjs` draws the `sheet` and `drawer` styles. Both show every section at once: each section is an ARIA group
with its name, and each choice a `menuitemradio`, so a screen reader reads the section with the choice. The sheet is a
glass card above the bar at the end side. The drawer covers the whole height of that side and has a header with a close
button. Below 620 pixels both get the header, below 480 they fill the player, and in an upright player they lie along
the bottom in one column. A television keeps these sizes, fills the focused choice with white and moves the sheet 1.5 times as far from the edges, clear of its larger bar. The UI machine moves the highlight (`umbra/ui/flat_menu.h`), and a pick sends `MENU_PICK`
with the section above the low 16 bits of its argument. Audio or subtitles with more than two choices open a page.
Panels of plug-ins use the same card with one page at a time. With more contrast or less transparency the sheet is
nearly opaque.

A player that is higher than wide has the upright bar of an official theme (`data-upright` on the root), from 240
pixels. The bar leaves out the volume and picture-in-picture buttons and shows the time at every width. Its progress
bar and bottom shade look as they do with the pointer near the bar, whether or not there is a pointer. A bar
of one row shows the elapsed time alone, unless its theme puts the two times apart or the progress bar at the edge.
While the settings are open, the controls and the captions are hidden. The centre play button has its full size at every
width.

`menu_motion.mjs` plays the motion of that panel:

- It grows out of the settings button in 180 ms while the button's icon turns, and shrinks back in 110 ms. While it
  shrinks, the menu is inert and already counts as closed.
- Controls and captions that it covers fade with it.
- A page slides in from its side in 200 ms while the old one fades and the height follows.
- A new check mark grows in place.

The sheet rises into place in 180 ms. The drawer comes from the side that it sits on in 220 ms, and its height stays
the same between pages.

`ui.motion.reduce` and the reduced-motion preference turn all of it off.

In a wider player the captions stay beside that panel. `captionsBeside` gives the room that is left, and
`CaptionLayer.setAside` wraps and centres the captions in it. They slide there in 200 ms and back when the settings
close. Captions in a region, vertical captions and image captions only move when the panel overlaps them. With
`text.layout.avoid_controls` off, no caption moves.

`menu_list.mjs` draws the `list` style. It covers the whole player with a shade that is darkest behind the choices, and
it hides the controls and the captions. The categories stand right-aligned beside a column of choices 200 pixels wide,
140 in a small or an upright player, and a dot marks the chosen one. A right-to-left layout mirrors both columns. A
plug-in panel has its title in place of the categories. Both columns slide in from the side of the choices and leave in
one step, a change of category moves only the choices, and the dot travels to a new choice. A television keeps the same
text and columns, fills the focused row in white, pads the rows at their sides, brings the columns closer and tints the
shown category. In settings, choosing a category keeps the focus on it, the arrows move between the columns, and Back
closes the menu. On a plug-in page, Back returns to the parent page or closes the panel from its root. The
[headless UI](ui.md#menu-tree-and-pointer-selection) holds the shown category, so the desktop player behaves the same.

## Preferred aspect ratio

The element applies the `size` section of the UI, which carries the ratio that
[Preferred aspect ratio](ui.md#preferred-aspect-ratio) computes: `ui.size.aspect_ratio` in `fixed` mode, and in
`dynamic` mode the same value until the first picture and the picture's ratio, within the two bounds, afterwards.

It writes `aspect-ratio` into a `:host` rule of its Shadow DOM, never into the `style` attribute, so every page rule
for `<lux-player>` wins:

- A page `aspect-ratio` replaces the preferred one.
- A page that gives both `width` and `height` gets that box, because CSS ignores a ratio there.
- A page that gives one of them gets the other from the ratio. A height alone therefore sets the width, instead of the
  player filling its container.

Before the UI exists the player is 16:9. Once a ratio applies, the element drops that built-in box from its root and
keeps the ratio on the host. While the ratio supplies the height, the player grows to fit four minimum targets and
the wrapped controls on `mobile` and `tv`. Between 240 and 339 CSS pixels, the four-target minimum is capped at the
height of a 16:9 player so the shorter control bar can fit. Below 240 CSS pixels the passive progress line and
remaining targets fit in the chosen ratio. The host uses `clip-path` with layout containment to preserve the content
minimum in WebKit. The frame is a flex column at least as high as the host so the root's minimum height reaches the
host in Firefox.

A new ratio is one transition of `motion.duration.medium`. It applies at once the first time, on the way back from
fullscreen or picture-in-picture, and under reduced motion: `ui.motion.reduce` of `always`, or `platform` with
`prefers-reduced-motion`. With `never`, the duration still follows the page's motion context, as
[Accessibility](#accessibility) describes.

While the section is not `active`, in fullscreen and picture-in-picture, the element ignores it and keeps the last
ratio, so the page does not reflow behind the player. A browser sizes a fullscreen element to the screen whatever its
ratio is.

## What the element draws

Each frame the UI reports which sections changed. The element reads only those and updates the matching DOM.

| Section | What it draws |
| --- | --- |
| `controls` | One node per control, keyed by name and placed by the theme's layout, or without one in its slot (`progress`, `leading`, `trailing`). A button gets its label from `label_key`, its icon from `icon_token`, `aria-pressed` from `pressed`, and `aria-haspopup` and `aria-expanded` from `expanded`. A slider gets its range, value and `aria-valuetext`. A control that is not visible is hidden, and one that is not enabled is disabled. A custom control shows its label when the icon token is not in the shared set. |
| `size` | The `aspect-ratio` of the host, as [Preferred aspect ratio](#preferred-aspect-ratio) describes. |
| `menu` | The open level of the settings menu with `menuitem`, `menuitemradio` and `menuitemcheckbox` rows. A submenu level has a back button above it. The highlighted row has DOM focus. Labels with unknown keys fall back to the key, so a stream's own text shows as given through `menu.literal`. |
| `seek_bar` | Buffered ranges, cue markers, the played fraction and the time text, from the playhead. While the playhead's rate is not zero, the element repaints from `requestAnimationFrame` using the machine clock and does not read a section; it stops when the rate is zero or the controls are hidden. A scrub shows the scrub position. |
| `focus` | DOM focus follows `focus.target` when the section changes. On the TV layout, focus stays on Picture-in-Picture while toolbar navigation is active. |
| `announcements` | New sequence numbers are written to a polite or an assertive live region. |
| `modes` | The spinner, the [playback error panel](#playback-errors), chrome visibility, the ad band (`ad.pod_position` and `ad.countdown`), the poster and the layout and phase attributes on the root. While picture-in-picture suspends the interface, the controls and the caption overlay are hidden. |

It also reads the theme sections that the next part describes, and the `layout` and `progress` sections.

### Playback notices

`modes.notice` draws the [default notice](theme-bundle.md#notices) in a polite live region. The card is the `notice`
part and its button the `notice-close` part. The button sends `DISMISS_NOTICE`.

`modes.reconnecting` is present while playback waits for a dropped connection. The player dims the picture and draws
the `reconnecting` part, a status under the spinner.

#### The loading ring

In a theme with a centre play button, the loading and buffering ring stands exactly where the triangle of the big play
button is, with the same centre and the same drawing area of 24 units. In those units the ring has radius 7, a line of
2.4, round ends and an arc of 288°.

| Player width | Drawing area | Ring height | Line | Centre |
|---|---|---|---|---|
| 620 and up, or upright | 72 (Laser and Beam 60) | 49 (41) | 7.2 (6) | 50% |
| 480 to 620 | 54 | 37 | 5.4 | 50% |
| 340 to 480 | 52 | 36 | 5.2 | 41% |
| 240 to 340 | 42 | 29 | 4.2 | 37%, or 28% where the bar is tall |
| Under 240 | 36 | 25 | 3.6 | 46%, where the small play button is |

With a disc (Lantern, Haze, Opal, Firefly and Daylight) the drawing area is 36, 30, then 28 below 480 px. From 240 to
340 px there is no big play button, and the bar is tall in Opal and, while a live stream can rewind, in the glass themes
and Horizon. The player works that out from the layout: a glass bar with two rows, or a live stream that can rewind with
a glass bar or three rows.

- A theme with a disc keeps the same disc behind the ring. When play turns into loading the disc neither moves nor
  blinks; only the drawing inside changes, in 0.16 s. Without a disc, the ring and its still soft shadow fade in
  together in 0.16 s, and out again the same way.
- The ring turns once a second, and once every 3 seconds with reduced motion. Only the ring turns; its shadow stays
  still.
- "Reconnecting…" stands 10 px below the ring, or below its disc in a theme with one, and the ring does not move for
  it. At widths of at least 340 px and less than 620 px, landscape players with a glass control bar place the attempt
  number on the same line with a 7 px gap. With statistics open, the ring still moves to the free side.
- The wait before the ring appears, `ui.spinner.delay_ms`, is unchanged.

`web/loading_ring.mjs` places the ring and its shadow, and `web/centre_play.mjs` keeps the disc while the ring turns.

### Playback errors

The error panel uses the [centred default](theme-bundle.md#playback-error-presentation). Its title and advice
come from the UI catalogue. The panel replaces the control rows, menus, captions and statistics.
During an ad break, the ad controls stay visible and the panel waits until the break ends.
The retry button reloads and plays the current source if the projection marks the error as retryable.
It resumes from the projected playhead on seekable media and uses the default start for live streams with rewind disabled.
Clicking the code copies the code to the clipboard. In the TV layout the code is read-only and
directional navigation reaches Retry and Leave full screen. The exit button works in native element
fullscreen and pseudo-fullscreen.

`player.setSetting("ui.error.details", true)` adds More details to errors that recorded something, as
[playback error presentation](theme-bundle.md#playback-error-presentation) describes. Escape closes the open rows
first. The `error-details-toggle`, `error-details-back` and `error-details` parts style the two buttons and the rows.

When an on-demand video ends, the transport button in the bar is labelled Replay. The built-in
`replay_centre` button sits over a full-player shade and invokes the same playback action as the bar.
The centre button and its shade follow control visibility, including during picture-in-picture and ad breaks.
Both buttons use the shared circular Replay glyph. A theme with a disc or glass centre play button puts Replay on the
same disc, with the smaller glyph. A solid theme surface named `replay-disc` overrides the disc colour.

### Up next and finished live streams

Set `nextVideo` to offer a video when the current one ends:

```js
player.nextVideo = { title: "Chile", src: "chile.mp4", poster: "chile.webp", duration: 754 };
player.addEventListener("playnext", (event) => loadTheOneAfter(event.detail));
```

Only `title` is required. `duration` is in seconds. A card shows the video with an eight-second countdown, Play
now and Cancel. When the countdown ends, or on Play now, the element clears `nextVideo` and fires `playnext`.
Unless the listener cancels the event, the element then sets `src` and plays. Without `src`, the listener loads
the video itself.

The card shrinks with the player: below 480 px it drops the thumbnail, below 340 px the duration and the finished
seek bar, and below 240 px it keeps the title and Play now. It is never shown over an ad. A finished live stream
says "This live stream has ended" in place of the card.

From 480 px the theme's `settingsMenu` sets the look: a panel above the bar, a wider glass sheet, a drawer over the
full height, or a plain list at the end side. On an upright themed player from 240 px the card lies along the bottom
instead, under a Replay button of full size. The card rests where the theme's captions do
(`ui.controls.spacing.captions_px`), 6 px higher on an upright player. On a
television Play now is dimmed until it has focus. The layout follows the [desktop card](desktop-ui.md#up-next). The
card slides in and the ended line rises, unless motion is reduced.

## Themes

The machine resolves the theme, as [UI projection](ui-projection.md) describes, and the element draws the result. It
builds everything through the DOM and CSSOM APIs, with no `innerHTML`, no `<style>` element and no `style` attribute
written as text, so a page can use `style-src 'self'`. A page that runs the Wasm engine also needs
`'wasm-unsafe-eval'` in `script-src`, with or without a theme.

| Section | What it draws |
| --- | --- |
| `theme_tokens` | One `--lux-*` custom property per token, in a constructed style sheet adopted by the shadow root, under `:host`. |
| `theme_icons` | SVG elements built from the drawing. Only listed element and attribute names are copied, and token paints become `var(--lux-…)` references. An icon the theme does not draw keeps the shared image. |
| `theme_surfaces` | The background of each region that names a surface. A glass surface is drawn as [Glass surfaces](#glass-surfaces) describes. A decoration that the surface names is stretched along the top of the region, at the height of its view box. |
| `layout` | A `.region` per region and a flex row per row, with one growing item. Controls go into the slots the layout lists them in. |
| `progress` | The time mode and whether the clock can cycle. A layout with both time items splits the clock labels. |

Custom properties that a page sets on the `lux-player` element outrank the theme, because an outer rule wins over
`:host`. A value the player only inherits, such as one set on `:root`, does not. The `page-tokens` attribute removes
the theme's properties, so a page that restyles from `:root` with the token stylesheet keeps doing that. Layouts and
icons still come from the theme.

The element reports the context the theme is resolved for when the UI is created and when it changes. Colour scheme,
contrast and motion follow the media queries, and the `data-lux-scheme`, `data-lux-theme`, `data-lux-contrast` and
`data-lux-motion` attributes on the element or on `:root` outrank them. Density follows the device and input. A
laptop uses `tablet` after touch and `desktop` after mouse or pen input. The `data-lux-density` attribute on the
element or on `:root` takes precedence. Dynamic range is standard unless `data-lux-dynamic-range` is `hdr`. The gamut
is the widest that the screen matches and `CSS.supports` accepts, so colours arrive as `rgb()`,
`color(display-p3 …)` or `color(rec2020 …)`.

The `title` item of a layout is a `title` slot for the application's own content. The statistics and
picture-in-picture buttons sit before the last `trailing` slot, or at the end of the last row when the layout has
none. A control that the layout does not place is kept out of sight.

When the active theme declares a clock cycle, click or tap either time label to switch modes. A focused label also
responds to Enter and Space. A live clock, a clock without a known duration and the elapsed-only label in a small
player are read-only.

Captions are not a section. The element creates a [caption layer](web-caption-layer.md) over the `captions` part when
it creates the UI, with a `LuxCaptions` source from `captionsFactory` (a seam like `uiFactory`; a player without the
functions leaves the layer out). Whenever the chrome renders, the element starts the layer if a caption or subtitle
track is showing and no picture-in-picture suspension is active, and stops it otherwise. It passes the top of the
controls to the layer while `modes.chrome_visible` is true. The `captions` slot stays for the application's own
captions.

The element has no timer. The auto-hide, the spinner delay and the value-text sampling are timers inside the
machine, and the element only draws what the next frame says.

### Switching themes

Setting `ui.theme.id` or `ui.theme.options` on the player is a live change. The next frame marks the theme sections
and the layout that differ, and the element applies them to the controls it already has. It does not create a new UI,
so focus and custom controls stay, and playback is not touched. A live switch draws what a new element would draw
with the same settings.

## Theme animations

The element plays the animations of the `theme_animations` section when the `animation` section says that a slot
starts or loops. It decides nothing about timing: `umbra::ui` publishes the starts, and under reduced motion the theme
section holds only the reduced variants. A slot plays with the Web Animations API, which needs no style sheet or
`style` attribute and so works under `style-src 'self'`.

- `theme_motion.mjs` holds the arithmetic of the resolved form: easing, keyframe values and outlines. A sampled spring
  becomes linear keyframes, and every path is written as cubic segments so that two outlines interpolate.
- `theme_animator.mjs` turns tracks into animations. Where the engine has no CSS `d` property, which is WebKit, it
  morphs outlines in script on each frame. It reads the progress from an animation on the same element, so delay,
  stagger, direction and looping behave as they do elsewhere. A gradient stop offset is scripted in every engine.
- `theme_stage.mjs` finds what a target names in the element.

In a `path` track, `from` and `to` are the slot's first and last icons, so a reversible slot draws the right outline in
both directions. For `volume` they are the icons the control changes between, and for `seek` both are the icon on show.

The element skips the starts it did not show while it was disconnected, and stops a `controls.hide` animation as soon
as the controls are visible again. When the animation definitions change, the element stops the previous animations
and applies the new definitions to subsequent starts and active loops.

A transition never moves a hit target or a focus ring. For `translate`, `scale` and `rotate` on a region, the element
moves what the region draws: its surface, its decoration and the icons, labels and tracks of its items. The surface is
drawn by a temporary layer while the animation runs. The buttons, the seek input and the volume slider stay where they
are.

| Slot | What the element animates |
|------|---------------------------|
| `controls.show`, `controls.hide` | The layout regions and their items. A theme with either slot replaces the element's own fade for it, and hiding controls stay visible until the animation ends. |
| `loading`, `buffering` | The spinner icon, with any decoration of the slot behind it |
| `playPause`, `volume`, `fullscreenToggle` | The icon of the play, mute or full screen button |
| `seek` | A `seek_back` or `seek_forward` icon and the slot's decorations, shown over the left or right of the picture for the length of the animation |
| `scrub` | The `track` target. The element draws no knob or time preview of its own, so those targets have nothing to move. |
| `error` | An `error` icon above the error text, and `region.<name>` targets. The icon shows for as long as the error does, whether or not the animation plays. |
| `captionsToggle` | Nothing: the element has no captions button |

## Ambient fill

With `ui.video.fill.mode` set to `ambient` by the theme or its `fill` option, the element draws a copy of the picture
that covers the box, behind the picture
([ADR-0070](../adr/0070-size-the-player-from-a-preferred-aspect-ratio-and-fill-the-frame-through-bounded-filter-stacks.md),
"Fill"). `web/ambient_fill.mjs` owns it. The default mode is `solid`, and then nothing is created and nothing runs.

- The copy is a WebGL 2 canvas, the `ambient` part, whose longer side is at most 256 pixels. CSS scales it to the box.
  Every intermediate texture fits in that working image. A reusable canvas crops and scales larger pictures before
  the WebGL upload. The blur and filter passes use the resulting texture, including when a paused picture needs a new filter.
  The renderer crops and scales as it samples, then defers the upload, blur and filter passes until it needs the sample
  for compositing. In a cross-fade it uploads in one frame and runs the blur and filter passes in the next, so that no
  animation frame does both. The fade first shows the new sample one frame later. A cross-fade takes one draw, and the
  renderer skips the draw when the image is unchanged.
- The canvas has the standard sRGB range, so the copy is never brighter than SDR reference white, also for HDR
  pictures.
- A new sample is taken at most every 100 ms and cross-fades from the last one over 100 ms. The first sample fades in
  from the fill colour over 200 ms. A paused picture is not sampled again.
- On the native and MSE paths the source is the `<video>` element. On the WebCodecs path it is each decoded frame,
  which the canvas presenter announces with a `luxframedrawn` event, and the presenter leaves the area around the
  picture transparent while the copy shows. The event carries the frame, its display size as decoded and its
  clockwise [rotation](port-contract.md#video-rotation). For a quarter turn the fill measures the upright picture and
  turns the frame as it draws the working image, so the copy lies the same way round as the picture.
- The pass is skipped when the picture covers the box.
- The `ui.video.fill.filter` stack is applied in the working image: first a `blur` with `radius_percent`, then every
  other operation in list order in one final pass, with the rules of the
  [port contract](port-contract.md#filter-stacks). The vignette and the noise are measured on the working image, and the
  noise is a tile the element uploads once. A tint from a wider palette is converted to sRGB and clipped. A stack that
  names a [registered effect](#registered-effects) draws the effect when the application registered it on this
  element, and its built-in fallback otherwise. A stack that is missing from the theme, has a blur in pixels or after
  another operation, or holds an unknown operation draws the fill colour.
- A new stack filters the last sample again and cross-fades to it, also while the picture is paused. So does a newly
  registered effect.

The fill colour shows instead, from the next presentation and with every sample discarded, when any of these holds:

- the media is protected: the video has media keys or has reported `encrypted` since it was last emptied;
- the browser asks for reduced motion, reduced transparency, more contrast or forced colours, or
  `ui.motion.reduce` is `always`;
- the profile is `low_memory`, or it is `auto` and the device reports 1 GiB of memory or less;
- the Compute Pressure API, where the browser has it, reports `serious` or `critical` processor pressure;
- WebGL 2 is missing or its context is lost.

A failed sample, such as a cross-origin picture, keeps the load solid. So does a dropped frame while the copy runs.
Frames dropped within a second of the start, a seek or a change of page visibility are not counted.

### Registered effects

`registerVideoEffect(effect)` is `experimental`: its shape may change in any release before 1.0. It gives the element a
WebGL fragment shader for a named effect, the extension point of
[ADR-0070](../adr/0070-size-the-player-from-a-preferred-aspect-ratio-and-fill-the-frame-through-bounded-filter-stacks.md)
("Filters") with the interface of
[ADR-0083](../adr/0083-register-native-video-effects-per-renderer-and-draw-them-as-the-final-pass.md). A theme refers to the effect by name and never carries the code. The registration belongs to the one
element, lasts as long as the element does, and a later registration of the same name replaces the earlier one. It
can be made before or after the element is connected.

| Member | Type and default | Meaning |
|--------|------------------|---------|
| `name` | string, required | The name a theme uses: three to eight lower-case segments separated by dots, at most 128 characters |
| `fragment` | string, required | The source of a GLSL ES 3.00 fragment shader, starting with `#version 300 es` |
| `parameters` | list of `{name, value}`, empty | Up to 16 numbers in slot order. `value` is the default and is 0 when left out. A name is `[a-z][a-z0-9_]{0,31}` and appears once |
| `blur` | boolean, `false` | Whether the shader samples the picture after the leading blur of the stack |
| `passes` | number, 1 | The passes the effect needs after the blur. Only 1 can be drawn |

The method returns one of these strings and never throws for a refused effect:

| Result | Meaning |
|--------|---------|
| `registered` | The element keeps the effect |
| `invalid_name` | The descriptor is not an object, or the name does not have the form above |
| `invalid_parameters` | More than 16 parameters, a repeated or malformed name, a value that is not a finite number, or a `blur` that is not a boolean |
| `unsupported_passes` | `passes` is not 1. The effect is not kept, so its stacks draw their fallback |
| `missing_shader` | `fragment` is not a string with content |

The element links the shader with its own vertex shader and draws it as the single final pass of the stack, in place
of the built-in operations, into the working image. The shader may declare any of these, and what it leaves out is
not set:

| Declaration | Value |
|-------------|-------|
| `uniform sampler2D image` | The working image, with linear filtering and clamped edges |
| `uniform vec2 extent` | The size of the working image in pixels |
| `uniform vec4 parameters[4]` | The 16 slots. Slot `i` is `parameters[i / 4][i % 4]`. The theme's values replace the defaults by name |
| `in vec2 position` | The place of the pixel in the working image, from 0 to 1 on each axis |
| one `out vec4` | The result as non-linear sRGB with straight alpha |

The names `crop` and `flipped` belong to the vertex shader. Where the result's alpha is below 1, the fill colour shows
through, as it does for a built-in stack. With `blur` set, the input is the picture after the `blur` at the head of the
stack's fallback, so a stack has one leading blur whichever of the two draws the final pass. Without it the shader
receives the unblurred copy.

The fallback of the stack draws instead whenever the effect cannot: no effect of that name is registered on the
element, the theme passes a parameter that the registration does not declare, the shader does not compile or link, or
it declares one of the uniforms above with another type or a longer array. An active sampler other than `image`
also selects the fallback. A shader that fails is not compiled again until the effect is registered again or the
WebGL context is restored.

```js
const status = document.querySelector("lux-player").registerVideoEffect({
  name: "com.example.effect.warmth",
  parameters: [{ name: "amount", value: 0.2 }],
  blur: true,
  fragment: `#version 300 es
precision highp float;
uniform sampler2D image;
uniform vec4 parameters[4];
in vec2 position;
out vec4 colour;
void main() {
  vec4 pixel = texture(image, position);
  colour = vec4(pixel.r + parameters[0].x, pixel.g, pixel.b - parameters[0].x, pixel.a);
}`,
});
```

A theme then names it as
`{"op": "effect", "name": "com.example.effect.warmth", "parameters": {"amount": 0.3}, "fallback": [...]}`.

## Glass surfaces

A region whose surface is `glass` blurs and colours what is behind it, which on the player is the picture
([ADR-0070](../adr/0070-size-the-player-from-a-preferred-aspect-ratio-and-fill-the-frame-through-bounded-filter-stacks.md),
"Filters"). `web/glass_surface.mjs` owns it. The layer is the first child of the region, behind its controls and its
decoration, and needs no WebGL, script for each frame or copy of the picture.

- `blur`, `brightness`, `contrast`, `saturate` and `opacity` are written as one `backdrop-filter`, in list order. A
  percentage blur is a share of the shorter side of the region and follows its size.
- `tint`, `vignette` and `noise` are layers over the filtered backdrop, in list order, followed by the `tint` of the
  surface. A stack with one of the five functions after a layer cannot keep its order in CSS, so the region takes the
  fallback colour.
- Noise is the tile of the [port contract](port-contract.md#filter-stacks), drawn into a canvas. CSS can only composite
  it over the backdrop, so each pixel is made lighter or darker by `2 |2n - 1|` times the amount as coverage. That adds
  exactly `k (2n - 1)` at mid grey and is off by at most the amount elsewhere.
- A stack with a registered effect draws its built-in fallback. A stack that the theme does not define, or one with an
  unknown operation, takes the fallback colour.

`ui.surface.glass.enabled` is `false` by default. The web player does not yet apply the `settings` block of a theme, so
until it does ([#1764](https://github.com/LuisAhumadaMartens/lux/issues/1764)) an app turns glass on itself.

The fallback colour shows instead when any of these holds:

- the media is protected: the video has media keys or has reported `encrypted` or `webkitneedkey` since it was last
  emptied;
- `ui.surface.glass.enabled` is `false`;
- the profile is `low_memory`, or it is `auto` and the device reports 1 GiB of memory or less;
- the browser asks for reduced transparency, more contrast or forced colours, or the `contrast` context is `high`;
- the browser has no `backdrop-filter`.

Media queries, the contrast attribute and the video's events switch at once. A change of setting applies at the
element's next update, such as the next player event. `page-tokens` leaves glass off, because the page
then owns the surface colours.

The browser takes the backdrop from the nearest ancestor that is composited as one picture. While the controls fade in
or out, their opacity makes them that ancestor, so the blur appears when the fade ends.

## Fonts and the time display

For a theme whose font order starts with `inherit` and that bundles no font, the element sets no `font-family`, so its
text uses the font of the host page, which is the inherited font of
[ADR-0069](../adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md); characters the page font lacks fall through to the browser's
system fonts. The official themes instead name their own order, `Inter, -apple-system, BlinkMacSystemFont,
"Segoe UI", sans-serif`, at weight 500, so a page without any font or one that sets `font-family: serif` still shows
their text in a sans-serif. The browser downloads no fonts. If the system lacks Inter, the platform's interface font
fills in.
An app that wants the page's font sets `--lux-typography-font_family-ui: inherit` on the element, which wins over the
theme's value on `:host`, or uses a theme that starts with `inherit`. The time display always requests tabular figures. A hidden probe made of the ten digits sits in the
shadow root and a `ResizeObserver` watches it, so a change of font, whether the page font loads late or the page
changes it, measures the digits again. When their widths differ with tabular figures on, the font has none, and
`web/timecode.mjs` writes each digit of the time into an inline box as wide as the widest digit, in `em`. The time
display then keeps its width from `0:00` to `9:59` and from `10:00` to `59:59`.

### Bundled theme fonts

`web/theme_fonts.mjs` turns the [`theme_fonts` section](ui-projection.md#theme_fonts) into one `FontFace` for each
face, built from the bytes in memory, so no request is made and a policy of `default-src 'none'` needs no `font-src`.
The bytes are the sanitiser's output, and the element hands them to the browser unchanged. Each element names its
families `lux-theme-font-…`, so that a theme's font cannot collide with a font of the page or of another player. The
name holds a random part that each loaded copy of the module draws once, then a count of that copy's registrations
and the position of the family. Two copies of the SDK in one document, or an element that a document adopts from an
inline frame with its own copy, therefore never share a name. When a document adopts the element, the element builds
its faces again with that document's `FontFace` and registers them in that document's `document.fonts`.

A `fontFamily` token is written as the bundled families it names, the host element's computed `font-family` for
`inherit`, and `Inter, -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif` for `system`. A key with no accepted
font is left out, so it can never select an installed font of the same name. While a font is bundled, or the theme's
order does not start with `inherit`, the controls, title, menu, statistics, error, notices, ad band, spinner, and rotate
hint take `--lux-typography-font_family-ui`, and all of them but the error take the weight
`--lux-typography-font_weight-regular`. The time probe takes the same font, so the widths the player measures follow
it. The player measures them again when Inter arrives late. Captions, the `overlay` slot, and the ad container keep the page
font, and captions keep the rule of
[ADR-0093](../adr/0093-attach-caption-styles-apart-from-themes-and-resolve-them-beneath-author-styling.md).

CSS cannot write `inherit` inside a list of families, so the element copies the host's computed `font-family` into
the token and has to copy it again whenever the page changes it. A second hidden probe in the shadow root keeps the
page font and tells the element when to do so, in two ways:

- The probe has a discrete transition on `font-family` that lasts one millisecond. Its `transitionrun` event reports
  every change of the inherited list, including one that leaves the first font alone and changes a later one, or
  that swaps a font for another with the same metrics.
- In browsers without discrete transitions (`transition-behavior: allow-discrete`), the element checks the host's
  computed font when attributes on the host or its ancestors change, or when the probe changes size. It rewrites
  the tokens only when the host's font list changes.

The faces are in `document.fonts` only while the element is connected and has a player. A face the browser cannot
read is removed and its text falls to the next font. With `page-tokens` the element writes no token and applies no
bundled font by itself.

## Input

The element translates input into intents and keys and does not decide what they mean.

- A click on a control sends `ACTIVATE` with its `control_id`, or `ACTIVATE_CUSTOM` for a custom control. The volume
  slider sends `SET_VOLUME`.
- A touch tap on the surface sends `TOGGLE_CONTROLS`, including on touchscreen laptops. On a desktop layout a
  mouse or pen click sends `TOGGLE_PLAY`. While a menu is open a tap or click sends `BACK` instead.
- A mouse click on the seek bar sends `SEEK_TO_FRACTION`. A mouse or pen drag of at least three pixels sends
  `SCRUB_BEGIN` from the press position, then `SCRUB_MOVE` for each move. A touch pointer sends `SCRUB_BEGIN`
  on contact within the seek control, even if it stays still or moves vertically. It keeps scrubbing if it
  leaves the bar. The first pointer keeps control until the drag ends. Release applies the final pointer position
  before sending `SCRUB_END`. A fraction of zero is at the right edge of a mirrored bar and at the left edge
  otherwise. See [When a drag ends](#when-a-drag-ends).
- During a finger drag, the player stops pointer and gesture events from bubbling to a page carousel. The first
  finger keeps control while the player ignores other fingers. While a seek or volume drag is active, the player
  cancels `touchmove`. Long presses keep the drag active and open no context menu. A finger on the picture still
  lets the browser scroll the page.
- A tap outside an open volume popover closes it without activating the tapped control.
- A Mac with a touch screen can send a finger drag as scrolling on the seek bar. See
  [Scrolling on the seek bar](#scrolling-on-the-seek-bar).
- For a primary mouse press on the seek control, the element starts finger scrubbing if the press is more
  than 4 px from both the most recent cursor position and the most recent position older than 8 ms. An
  absolute press can then scrub on contact, and a mouse can still click immediately after a move. The
  element keeps the finger input mode through the release and its follow-up click. A device that moves the
  mouse cursor to the press point before contact uses the ordinary mouse seek behaviour.
- Pointer movement sends `POINTER_ACTIVITY` at most every 100 ms. A mouse entering or leaving the control bar sends
  `POINTER_ENTERED` and `POINTER_LEFT`. Touch pointers send neither.
- Clicking a menu row or pressing Space or Enter on it sends `MENU_PICK` with its index. The back button sends
  `MENU_BACK`.
- A control that takes focus from the keyboard, with `:focus-visible`, sends `FOCUS_CONTROL` so the machine's focus
  follows. A click does not, so arrow keys keep seeking after a mouse click on a button.

### When a drag ends

A drag of the seek bar lasts as long as the button or finger is down, also outside the player and the window. A
release that never arrives ends it too, and the value stays at the last held place:

- the first mouse or pen move without the main button, which changes nothing else;
- the window losing focus, or the page being hidden or left;
- a context menu opened by a mouse or pen, or a native drag starting;
- `pointercancel` or loss of pointer capture;
- the pointer leaving the page while it is not captured.

A mouse press that ends this way before it moves sends `SEEK_TO_FRACTION` for the pressed place. Another pointer
does not affect the drag. Only the window's own `blur` counts, so moving the focus between two controls does not
end a drag. Disconnecting the player, or a change that removes the seek bar, still sends `SCRUB_CANCEL`.

### Pointing and gliding

The solid part of the seek bar is where playback is. The soft part, the theme's played colour at 50% over the
empty and buffered parts, is what a click would add or take away. A mouse or pen over the bar draws it from the
dot to the pointer. Pointing behind the dot ends the solid part at the pointer and leaves the dot in place. The
soft part grows out of the dot in 170 ms with a cubic ease-out, follows the pointer without delay, and slides
back into the dot in the same time when the pointer leaves. There is none by touch, on the `tv` layout or during
an ad.

A press, a skip or any other jump glides the dot and the solid part to the new place in 170 ms. Another step
halfway starts from where the dot is drawn. A held dot stays under the pointer. Only the drawing glides: the
intent is sent at once. Nothing glides with reduced motion or during an ad.

### Keys

When `ui.keyboard_shortcuts.enabled` is on, the element sends shortcuts to `LuxUi.dispatchKey` and calls
`preventDefault()` when the shared map handles them. Either `c` or `C` sends the caption shortcut. Space and Enter
activate focused buttons and menu rows. Tab moves focus natively while the controls are visible and goes to the
machine to wake hidden controls. The element leaves keys with Control, Alt or Meta held to the browser. The seek bar
also handles Page Up, Page Down, Home and End.

When the setting is off, Space and Enter still activate buttons. The arrow keys send `SEEK_STEPS` on the seek bar
and `VOLUME_STEPS` on the volume slider. Use the arrow keys to navigate inside the settings menu. Escape returns to the
parent level or closes the menu at its root. Closing a menu opened from the keyboard returns focus to the control
that had it when the menu opened, normally the settings control. Tab and Shift+Tab dismiss the entire menu and
continue in the browser's tab order from the settings control.
On the `tv` layout the arrow keys and Enter still send `NAVIGATE` and `ACTIVATE_FOCUSED`, so a remote works whatever
the setting says. Arrow navigation follows the shared focus edges. At the end of the row, focus stays on the
current control.

## Scrolling on the seek bar

macOS can turn a finger drag into scrolling, so touch pointer events are unavailable for that gesture.
The player listens for `wheel` across its surface and uses the point where the gesture began to route it.

| Input | What happens |
| --- | --- |
| A detected finger scroll that starts in the grab area | Scrubs from the point touched and prevents page scrolling, even if it starts vertically or changes direction |
| A trackpad scroll that starts within 14 px of the seek line | With [`ui.scroll_on_line`](../reference/settings/ui.md#ui.scroll_on_line) set to `both` or `seek` (the default is `both`), scrubs from the playhead and prevents page scrolling. Either axis moves the seek line 1 px per 1 px; moving up or right moves forwards. The four modes select both controls, seek only, volume only, or neither |
| A mouse-wheel click on the seek line | With `ui.scroll_on_line` set to `both` or `seek`, sends one `ui.controls.seek_step_ms` step per click, independent of the reported pixel delta |
| A trackpad scroll over the volume control | With `ui.scroll_on_line` set to `both` or `volume`, adjusts volume continuously at 1 px per 1 px of the slider's range on its main axis and 96 px on the other axis; moving up or right increases it. Wheel clicks use one `ui.controls.volume_step` step (5% by default) |
| A scroll that starts elsewhere, or on a disabled line | Stays with the page. A gesture that began elsewhere can be claimed only after a pause longer than 300 ms |
| A pinch or momentum from a scroll that started elsewhere | Goes to the browser |

Browsers do not reliably identify wheel hardware. Pixel-mode notches are recognised from their delta
and legacy wheel values, so some trackpad events can be mistaken for wheel clicks. The short 0.17 s glide
after a wheel step is retained. Momentum added after a finger lifts is ignored.

For a detected finger scroll, the grab area extends 30 px above the track, 18 px below it and 12 px past
either end. Touch scrolling remains available in every `ui.scroll_on_line` mode. The first scroll event reveals
hidden controls and starts the seek. Settings, statistics, volume
controls and ads do not start a seek. The finger keeps control as it
moves outside the grab area. On contact, the track grows and any parked mouse hover clears. The time label
follows the finger while scrubbing.
The bar returns to its resting height immediately at the end of the gesture. The controls then stay visible for
the configured [inactivity period](../reference/settings/ui.md#ui.controls.auto_hide_ms), 3 seconds by default.

A touch screen that sends pointer events uses the same grab area while the controls are visible. A finger that
lands there starts the seek on contact, keeps it until it lifts and does not scroll the page. Buttons and other
controls inside the area keep their own presses. With hidden controls, a touch beside the bar is a touch on the
picture. An open menu, an ad, a card over the picture and the minimal player also leave touches beside the bar
alone. A mouse press more than 4 px from the last known pointer position counts as a finger here too.

The element compares the scroll location with the latest mouse position it observed more than 8 ms earlier
anywhere in its window. A scroll more than 4 px away counts as a finger drag. A scroll at the same point or
before the element has observed the mouse counts as a trackpad or tilt-wheel scroll. The standard `WheelEvent`
has no device type, and `sourceCapabilities.firesTouchEvents` describes whether the device fires touch events. Neither distinguishes
a touch screen that reports the contact as scrolling from a trackpad. Cursor history is cleared on a visibility
change or when the player disconnects. A scroll can be misclassified if the page missed a mouse movement
or if the window moved under a still cursor.

On the volume control, a trackpad or wheel scroll that began elsewhere stays with the page until more than
300 ms pass without a scroll event. A scroll that starts on the volume control stays there, but cannot take over
an active seek gesture. A detected finger scroll can start on the volume without waiting for a pause.

The first event whose `WheelEvent.momentum` is `true` ends the drag at the last contact position. With no momentum
event, the first frame at or after 420 ms of inactivity ends a finger drag. Further finger movement within
2 px of the last horizontal location and within 1.5 seconds of the last event resumes from the saved position.
A press or key ends the drag. Disconnecting cancels it.

Safari and other engines without `momentum` use the shape of the scroll deltas. Seven successive ratios between
0.72 and 0.995 in the same direction, each within 0.07 of their average, indicate a glide. The bar returns to
where this decay started. Changing direction, a new contact position, a gap of at least 120 ms, or a step
that grows by more than 12% and exceeds 1.5 px restores finger control. At the end of the
drag the player also checks for a longer decaying tail, accounting for irregular event spacing. This is an
estimate of the lift point from the input available to the page.

## Fullscreen and picture-in-picture

`web/presentation.mjs` (`PresentationController`) carries out the machine's `REQUEST_PRESENTATION` effect, which
reaches the element inside the user's gesture, and reports what the browser did with `notifyPresentation`. [ADR-0088](../adr/0088-prefer-native-video-fullscreen-on-phones-without-element-fullscreen.md)
chooses the web fullscreen mode. The element owns no mode logic of its own.

### Fullscreen modes

`ui.fullscreen.mode` selects the mode and the browser's capabilities decide whether it is possible. A preference that
the browser cannot honour falls back to `auto`.

| Mode (`fullscreenMode`) | Used when | How |
|-------------------------|-----------|-----|
| `element` | `auto` when no phone-native video mode applies and the document enables the matching standard or prefixed element method; `element` | `requestFullscreen()` on the `<lux-player>` element, so the controls, captions and ad container stay in the fullscreen subtree |
| `pseudo` | With a dialog and no usable element or native video mode, `auto` uses this mode on phones for canvas output, unavailable native entry, ads that need page controls, or a picture that the page turns upright. Other devices use it when the video exposes native fullscreen. The explicit preference is `pseudo`. | The frame displays the player through a slot in a native `<dialog>`. Calling `showModal()` brings the dialog into the top layer. |
| `native-video` | `auto` on a phone when the visible, unturned video exposes `webkitEnterFullscreen()`, even if element fullscreen is available or `webkitSupportsFullscreen` is still false before media is ready; or `native_video`, outside a client-side break and while the video element carries no [remaining turn](web-mse-player.md#remaining-turn) | `webkitEnterFullscreen()` on the video. Apple's controls replace the page controls; captions are mirrored to a native text track when enabled |
| `null` | No mode is possible, as on a TV browser with no fullscreen | The fullscreen control is hidden and `requestFullscreen()` rejects with `NotSupportedError` |

`fullscreenMode` reports the active mode while the player is fullscreen, and otherwise the mode the next request
would use. `requestFullscreen(options)` and `exitFullscreen()` apply the same selection. A `fullscreenchange` event
bubbles from the element in every mode, including `pseudo` and `native-video`.
Native entry is called synchronously in the requesting gesture. A thrown, rejected or refused request is reported
as `uierror` and falls back to pseudo-fullscreen when the dialog is available.
The element reports whether `fullscreenMode` is available through `reportPresentationAvailable("FULLSCREEN", available)`.
The shared UI uses the report to exclude an unavailable fullscreen control from the controls and focus order.

Pseudo-fullscreen sizes the dialog to `100dvh`, falling back to `100svh` or `100vh`, and pads it with
`env(safe-area-inset-*)`. The host page needs `viewport-fit=cover` in its viewport meta tag for the insets to be
non-zero, and the demo sets it. The player locks scrolling on the document element and restores the previous
`overflow` and `overscroll-behavior` on both axes, including inline declaration priorities. Closing the dialog
with Escape or removing the player releases the scroll lock and reports `INLINE` to the UI machine.

### Fullscreen orientation

`ui.fullscreen.lock_orientation` defaults to `content`, which follows the video's shape.
The lock is requested on phones only. A phone is a device whose primary pointer is coarse and whose shorter screen
side is under 600 CSS pixels (`isPhone` in `web/presentation.mjs`). Tablets, desktops and televisions are never
locked, so an integrator who wants a tablet locked has to do it from the host page.

| Value | Request after entering element or pseudo-fullscreen |
|-------|------------------------------------------------------|
| `none` | Turns off the player orientation lock and leaves orientation to the device and its rotation lock. |
| `landscape` | `screen.orientation.lock("landscape")`, whatever the video shape. |
| `content` | `"landscape"` for a landscape or square video and `"portrait"` for a portrait video. |

Under `content` the controller uses the displayed picture's dimensions. It checks the orientation again when the
video or WebCodecs canvas reports a change in picture size while fullscreen. If the size is unknown at entry,
it waits for the dimensions before requesting a lock. `unlock()` runs on exit.

When a phone cannot lock the orientation, a wide video in page-owned pseudo-fullscreen turns the entire player
90 degrees clockwise while the phone is upright. Turning the phone to landscape removes the CSS turn. The player
stays upright for portrait videos, ads and the `none` setting. `auto` on an iPhone uses native video for a
presentable video, even when element fullscreen is available; its system controls replace the page controls.
Page fullscreen grows and turns in 280 ms in each direction, or switches immediately with reduced motion.

The `rotate-hint` can still appear for wide or square video in upright pseudo-fullscreen when the CSS turn is
unused and orientation locking is requested. It clears after 3.5 seconds, when the device turns, or when an
error appears. Native video fullscreen uses system controls.

Only Apple's video presentation mode counts as native phone fullscreen. Other phones keep element fullscreen with the
Lux controls. On Chrome for Android, the orientation lock follows entry into element fullscreen and is dropped on exit.
The Apple SDK's full screen controller declares its supported orientations and requests a geometry update
from the same setting (ADR-0069). tvOS does not rotate.

### Slide to enter and leave fullscreen

`ui.fullscreen.swipe_gesture` is off by default and takes effect during playback. Enable it to slide the
picture up from inline playback or down from page-owned fullscreen. The drag starts on the picture. The first 14 CSS pixels leave the picture in place, and
the motion must be at least twice as far vertically as horizontally. Sliding in the opposite direction leaves
page scrolling available. The seek bar, buttons, settings, statistics, messages and ads keep their own input.
In fullscreen, the top and bottom 24 CSS pixels are reserved for system gestures. A second finger cancels the slide.

The picture follows the finger inside a fixed black frame and slows as the drag gets longer. The controls fade
during the slide. At 72 CSS pixels the gesture adds a soft pull and gives brief haptic feedback where available.
Release there to switch presentation, or move back to 52 CSS pixels to disarm. Releasing an unarmed slide
returns the picture to rest without overshoot. The fullscreen request runs on release to preserve user activation.
A slide that opens or closes pseudo-fullscreen animates the player between its inline and fullscreen bounds
over 280 milliseconds. With reduced motion the picture stays still during the drag and presentation changes
immediately. System-owned native video fullscreen uses the platform's own gestures.

Some browsers refuse fullscreen after a slide because it does not count as a tap. iPad Safari is one of them.
The player then fills the page and reports no error; the browser's own bars stay. On iPhone, `auto` requests
native video fullscreen directly during the release gesture when the video is presentable. The fullscreen
button still opens real fullscreen. If the browser closes that fullscreen before the finger lifts, the slide
ends without another request.
See [ADR-0107](../adr/0107-slide-the-picture-to-change-fullscreen.md).

On a touch-screen Mac, a finger slide can arrive as scroll events. It uses the same thresholds and ends at the
first momentum event or after 420 milliseconds without events. Browsers without momentum information use the
scroll decay to estimate the lift point. The scroll gesture opens page-owned fullscreen because a wheel event
does not provide browser fullscreen activation. Trackpad scrolling remains available to the page.

After every fullscreen transition the element raises one `presentationresize` event on the element, two animation
frames after the change so the layout is final. Its `detail` has `presentation`, `fullscreenMode`, `width` and
`height`, measured on the fullscreen surface (the dialog in pseudo-fullscreen, the element otherwise). The IMA
session subscribes to it to call `adsManager.resize` with the matching view mode. A newer transition supersedes a pending event.

### Short and narrow players

The settings menu is never taller than the player. A list that continues below scrolls and fades at its lower end.
For the panel style, the fade appears when more than 6 CSS pixels of content remain below the visible area.
The live badge keeps the width of its label. In an unthemed live player below 340 CSS px, a label too long to fit
beside the other controls gives way to the badge dot; the button keeps its accessible name.

### Ad geometry

While `modes.ad.active` is true the root carries the input owner in `data-ad`. The element measures how far the control bar reaches up from
the bottom of the root and publishes it as `--lux-ad-controls-inset`, updated by a `ResizeObserver` on the root and the
control bar. The ad band occupies the strip between the container and the control bar. The band uses the theme's
primary text and base surface so that its countdown stays readable in each scheme. The player width controls which
details fit.

| Player width | Change to the ad band |
| --- | --- |
| Below 620 CSS px | The pod position reads “Ad 1/2”. Lux's Learn more action uses an icon and keeps its accessible name. |
| Below 480 CSS px | The status strip shrinks to 24 px. The gaps and button padding tighten, and the transport row uses the same opaque surface as the status strip. A touch player has no volume slider. |
| Below 340 CSS px | The pod position and the volume slider leave the band. Skip ad uses its icon and keeps its accessible name. |
| Below 240 CSS px | Learn more leaves the band. Play, mute, fullscreen and the available Skip ad action share the row. The status strip uses “Skip in 3” while waiting and shrinks to 4 px when empty. |

The player hides captions during the break and clears the inset when the break ends.

The control row shows the ad's progress beside Play: the time left and a bar that cannot be sought. It is a
`progressbar` with the parts `ad-progress` and `ad-progress-fill`. The fill is white unless the page sets
`--lux-color-seekbar-ad`. While the length is unknown the bar shows its rail only and has no value. A theme with a
glass bar keeps an opaque bar during the break.

A theme with `ui.controls.spacing` draws one row instead of the ad band and the control bar, laid out by
`web/ad_bar.mjs`. `data-ad-bar` on the root is `line`, `rows` or `edge` after the shape of the theme's bar, or `thin`
below 240 px.

- The row holds Play, the parts `ad-status` (the pod position, part `ad-badge`, and the time left) and `ad-progress`,
  then Learn more, Skip, the volume and fullscreen. While Skip waits, its text counts down.
- The bar stands on an opaque strip. The strip is measured: it ends 8 px above the controls, or 4 px above a glass
  panel, and the ad container ends where the strip starts. A glass theme keeps its panel 10 px off the sides and 8 px
  off the lower edge.
- The volume slider opens sideways inside the row, on the theme's side of the bar: mute comes after Play, or before
  Learn more and Skip, which never move. A slider above the bar would cover the ad.
- Upright players, players narrower than 340 px and touch players narrower than 480 px have no volume button during a
  break. `AD_VOLUME` holds one condition for each case, and `ReportAdVolume` tells the shared interface about it.
- Such a player offers **Unmute** while the sound is off or the volume is zero. The button comes first in the group on
  the right, so the other buttons and the ad keep their places when it goes. A television never shows it.
- `web/ad_sound.mjs` plays its exit: the cross fades, the waves grow, the icon fades after 700 ms, and then the progress
  bar takes its place. The label opens from “Ad 1/2” to “Ad 1 of 2” when that makes room for it. A countdown tick does
  not restart it. With reduced motion the same steps happen without movement.
- An upright player shows Learn more as an icon. Its one-row bar has no progress bar.
- Contents that do not fit leave in a fixed order, listed in `data-ad-fit`: the progress bar where it shares the row, the
  long pod position, the time left and the pod position. Play, Unmute, Learn more, Skip and fullscreen never give way.
  The bar is fitted again when the length of the clock text changes.
- Below 240 px the bar holds Play, Unmute, Skip and fullscreen over a 3 px progress line at the lower edge. Learn more,
  the pod position and the time leave it.

With `ui.progress.segments` set to `chapters`, which every official theme sets, the seek bar is cut at each boundary of
the [chapters track](../adr/0109-take-chapters-from-a-text-track-and-ad-progress-from-provider-events.md) with a real
gap: a mask on the track lets the picture show through, and nothing is painted over it. The gap runs through the empty,
buffered, soft and filled parts. It is 3 px wide where the line at rest is up to 5 px high, and 4 px in the others. The
cut ends are straight; only the ends of the whole line are round. `web/chapter_gaps.mjs` works out the gaps and the
mask.

- At least 16 px of line stay between a cut and the clear space around an ad mark, dot or dash. With less, the cut is
  left out and returns once that ad has played, so no short piece of line stands between them.
- There are no chapters on a live stream, during an ad, in a player under 240 px or on the volume.
- The time above the seek bar is headed by the chapter's name, on one line of at most 148 px that ends in an
  ellipsis. A chapter without a title shows no name.

The `seekbar-chapter` part is gone, since no element is drawn at a cut.

### Time above the seek bar

While a mouse or pen points at the seek bar, while any pointer drags it and on a television while it seeks, the time
of the place pointed at is drawn above the line. `web/seek_preview.mjs` holds its numbers and its style, and the look is
the same in every theme:

- The time follows the pointer, not the playhead. On a live stream with rewind it is the time behind live.
- The text is 12 px with tabular figures, white with a `0 1px 3px #000` shadow and no box. The chapter's name, weight
  650, stands 1 px above the time.
- The label is centred over the pointer, its lower edge 14 px above the line, and 34 px while a finger drags. Where
  the line runs along the lower edge of the player, the label clears the buttons: 50 px, and 57 px under a finger. Its
  centre stays at least 60 px from either end of the line, and 80 px while a finger drags.
- Over an ad mark that has not played yet, a bold "Ad" in `#ffc83d` stands beside the time.
- It appears and goes in 0.12 s, at once with reduced motion, and takes no presses. It goes when the pointer leaves,
  when the controls hide and when a drag ends or is cancelled.
- Captions keep at least 5 px away from it. In a player under 480 px they hide while a finger drags.

No preview picture is drawn yet ([#2477](https://github.com/LuisAhumadaMartens/lux/issues/2477)). Its place, 120 px
wide at 16:9 with 10 px corners and a 1.5 px border, 5 px above the name, is left clear in the design.

The seek bar, the content time, settings, the statistics panel and the picture-in-picture button are hidden during a
break, as [ADR-0042](../adr/0042-keep-player-chrome-off-the-ad-and-reduce-it-to-an-ad-band.md) requires. On inline mobile
and TV layouts, a break owned by an ad provider reserves a 16:9 ad surface with the band and controls below it. When
Lux owns the controls in a player with a preferred aspect ratio, or the theme draws the one-row ad bar, the ad surface
shares the available height with the band and controls so that they stay inside the player bounds.

The element enters ad mode from the events passed to `reportAdEvent`, which `attachImaAds` calls during a real break. It
keeps the state of the current break, so a UI rebuilt for a new language direction or factory returns to ad mode. A new
player forgets it. A page with its own ad provider calls the same method for linear breaks, and applies the `uieffect`
requests `SKIP_AD`, `AD_PAUSE` and `AD_RESUME` to that provider.

### Picture-in-picture

The picture-in-picture button, `pip-button`, is the built-in `pip` control. The element reports whether the browser can
enter picture-in-picture with `reportPresentationAvailable`, and the control is hidden during an ad break. On the MSE path,
where the `<video>` element is the output, the answer is yes when `ui.pip.enabled` is on and
`document.pictureInPictureEnabled` is true. The video element's `disablePictureInPicture` follows the same test, so the browser's own button is available
only when the setting is on. On the WebCodecs path, where the canvas is the output, the answer is yes when
`ui.pip.enabled` is on and the browser has
[Document Picture-in-Picture](https://wicg.github.io/document-picture-in-picture/), as
[ADR-0040](../adr/0040-fullscreen-and-picture-in-picture.md) decides.

On the MSE path, `RequestPresentation{picture_in_picture}` calls `requestPictureInPicture()`. The
`enterpictureinpicture` and `leavepictureinpicture` events report `PICTURE_IN_PICTURE` and `INLINE`, so the machine also
learns of entries and exits that the browser makes itself. A request for `INLINE` or `FULLSCREEN` leaves
picture-in-picture first. While in picture-in-picture the element ignores `fullscreenchange`, because browsers can leave
fullscreen as they enter it and the machine restores the earlier mode itself. A refused request reports the mode still
in force.

On the WebCodecs path, `RequestPresentation{picture_in_picture}` calls
`documentPictureInPicture.requestWindow()` with the canvas size, moves the canvas into the new window and stretches it
to the window with its aspect ratio kept. Leaving picture-in-picture, closing the window and detaching the player move
the canvas back to its place and restore its inline style. The controls and the caption overlay stay in the page, so
captions do not show in the window on this path.

The machine hides the controls and the caption overlay while it is suspended in picture-in-picture, and holds a
request made during an ad break until the break ends.

The `SET_CAPTION_MIRRORING` effect, which the machine emits on entry and exit only while `ui.pip.mirror_captions` is
on, starts and stops a [caption mirror](web-caption-layer.md#picture-in-picture-mirror) over the `<video>`. The
browser controls whether those cues appear in the floating window and how they are styled. Chromium's native video
window has an [upstream limitation for closed captions](https://github.com/w3c/picture-in-picture/blob/main/implementation-status.md#notes).
The element still forwards every effect as `uieffect`. A mirror needs
a caption source, so an element without `captionsFactory` output mirrors nothing. Detaching the player, replacing the
caption source and disconnecting the element stop the mirror, and detaching also forgets that mirroring was
requested, so a new UI never mirrors before the machine asks for it.

With `ui.pip.auto_enter` on, the connected element uses the automatic entry hooks its browser exposes. The
Media Session action sends `APP_BACKGROUNDED` for an automatic request and `ENTER_PIP` for a user action.
The element also sends `APP_BACKGROUNDED` and `APP_FOREGROUNDED` on `visibilitychange`. If an ad break holds an
automatic request, returning to the tab cancels it. If the browser refuses a request, the element reports its
current presentation mode.

Disconnecting the element or detaching its player clears its native video opt-in. Among Lux elements, only
the last one to register the Media Session action clears it. Each successful registration replaces any
previous registration for that action in the same document.

| Browser | Automatic entry hook | Browser test evidence |
|---------|----------------------|-----------------------|
| Chromium | Desktop Chrome can deliver the Media Session action on a tab switch when the media and site meet its eligibility rules. [Chrome eligibility rules](https://developer.chrome.com/blog/automatic-picture-in-picture-media-playback) | Chromium 159 accepts the registration. The test delivers the action from a trusted click while paused and while playing, then observes native PiP entry and exit. |
| WebKit | Where supported, the video reflects `autoPictureInPicture` as an HTML attribute. [WebKit property implementation](https://github.com/WebKit/WebKit/commit/396f000caabcc215d7cce0ffc5f5663352812a38) | WebKit 27.2 on macOS sets, clears and restores the native opt-in as the player connects and disconnects. |
| Firefox | Firefox also offers browser-managed PiP controls. [Firefox PiP settings](https://support.mozilla.org/en-US/kb/turn-picture-picture-mode) | Lux automatic entry remains unverified. |

Native entry on tab or app switch still needs a browser or device run that can drive the platform trigger.
The real-device check belongs to the checklist in #22.

## Custom chrome

The shared Settings menu provides the Captions and Speed submenus. Captions appears when a subtitle or caption track
is present. The shared keyboard map handles `c`, so turning captions back on restores the last selected track.
The volume slider follows [Volume](ui.md#volume). `web/volume_slider.mjs` holds its styles and measurements: it draws
the line, the dot and, for a glass theme, the capsule, and keeps the range input, transparent, on top for the pointer,
the keyboard and screen readers. Keyboard focus opens it at once. When the up or down arrow changes the volume with no
control focused, it shows for 1.2 seconds. On a page that cannot set the volume, on a phone or tablet and on a
television, the input leaves the page and the accessibility tree.

The mute button shows `volume_off` when the player is muted or its volume is zero, `volume_low` below half
volume and `volume_on` from half volume up. Unmuting a player whose volume is below 0.05 sets it to 0.5, so
the button never leaves the viewer in silence.

An application adds its own buttons with `registerControl({name, labelKey, iconToken, slot})`, which returns the
control identifier, and changes them with `updateControl(name, {visible, enabled, pressed})`. The machine draws each
one as a custom control in the slot it names and hides it during an ad break. Content placed in the element's
`control-<name>` slot replaces the button's icon and label, and activating the button raises a `uieffect` event with
the name. The element keeps its registrations and their latest changes, and replays them on every UI it creates, so a
control outlives `detachPlayer()` and a new `attachPlayer()`. The names of the built-in controls are taken, and a UI
holds at most 64 custom controls ([custom controls](ui-projection.md#custom-controls)). With a UI attached,
`registerControl` throws when the UI refuses the control and the element does not keep it. Without one the element
keeps the registration and returns `null`, and a refusal arrives as a `uierror` event when the next UI is created.

The statistics panel shows the same rows and graphs in every theme, from the player's
[playback report](observability.md#local-playback-history) and `getStatistics()`. The rows are in three groups:

| Group | Rows |
|---|---|
| Picture | Size and frame rate, quality and why it plays, codec and range, audio |
| Playback | Stalls and stalled time, quality changes, dropped frames, decoder |
| Session | Time to start, last error code if the player has shown one, Lux version and session |

Three graphs cover the last 60 seconds on one timeline: the buffer in
seconds, the network speed as a line over the chosen quality as a stepped area, both in Mbit/s, and dropped frames per
second, or the delay behind the broadcast on a live stream. Pointing at a graph reads that second in all three. A stall
is the only thing drawn in red. A value the player does not know reads as `–`.

A player narrower than 480 CSS pixels has no graphs: the rows fill it, scroll, and add the average bit rate, the network
speed, the buffer ahead and the live delay. While a menu is open a player of 620 CSS pixels or more keeps the graphs
alone, and a narrower or a portrait player hides the panel until the menu closes. A television has no copy button.

The copy button copies every row, the four extra numbers and the diagnostics the panel does not draw: the position, the
display box, the rendition cap, the output path with its reason from the
[output selection](web-output-selection.md), the browser's `decodingInfo` answers from `decodingProbes`
([capability probes](web-output-selection.md#capability-probes-in-the-shipped-player)), and the lines from `statsExtras`. The panel updates once a second
while it is open and reads nothing while it is closed. It is the one place that reads playback state from the player.
The player collects the report from the moment it is attached while `ui.statistics.enabled` is on.

A theme sets the ground the panel stands on with its
[`statistics.surface`](../guides/designing-a-theme.md#statistics): a dark box, bare text over a fading shade, a frosted
box or a flush corner. The frosted box is solid when the browser cannot blur, and under reduced transparency, raised
contrast or forced colours. A player too narrow for graphs uses one plain dark fill in every theme. The desktop renderer
draws the same four looks. The native and television renderers do not have the panel yet.

### App panels

Call `element.showPanel(page)` after the UI is available. The root has kind `page`, with an `id`, a localised
`label` and a non-empty `children` array. A page may also have plain-text `body`, a `percentage` from zero to one
hundred. Each child is another page, a `choice`, a `toggle`, or an `action`. Set `disabled: true` on a child
to display it without accepting input. Choices can show `answer: "correct"` or `answer: "wrong"` feedback.
Actions perform a one-shot operation and close the panel. An app can display the available chapters in the same
menu style as settings.

```js
element.showPanel({
  id: "chapters", kind: "page", label: "Chapters",
  children: [
    { id: "opening", kind: "choice", label: "Opening", selected: true },
    { id: "credits", kind: "choice", label: "Credits" },
  ],
});
```

Listen for `uieffect` and read `event.detail.panelChoice` to receive the `panelId` and `itemId`. A choice or action
closes the panel. A toggle keeps it open, so the handler can update the description and call `showPanel` again with
the same panel identifier. Back returns to the parent page or closes the panel from the root.

An ad break or picture-in-picture dismisses the panel. `showPanel` returns false during either, or if the UI has
yet to start. Identifiers must be unique within the panel. Invalid descriptions raise an error. The `LuxUi`
binding exposes the same operation and sends the choice through its `effect` event.

### Opening statistics

The control bar has no statistics button. A theme may list Statistics in its settings menu. Holding the settings button for five seconds, by mouse, finger, Enter or
Space, shows five squares, and entering up, right, down, left and up opens the panel
([ADR-0104](../adr/0104-open-statistics-with-a-hidden-hold-and-code.md)). Arrow keys enter a direction while the squares
show, and swipes of more than 26 CSS pixels do by touch, where the word Swipe appears under the squares. Alt with the
arrows enters the code without the hold. Nothing changes for the first 0.6 s of a hold. Then the settings icon turns
once and the other controls fade back. Releasing early opens the settings as a press does. A finger may drift 44 CSS
pixels and a mouse 24 before the hold cancels, and a mouse that leaves the player cancels it too.

A wrong direction shakes the squares and clears them. An idle code clears after four seconds. A tap, Back, Escape or
Tab leaves the squares. The panel stays while the controls hide and while the settings menu is open. Holding the
settings button again, or entering a direction with Alt, closes it, as do its close button and Escape. The second
button copies every row as text; the TV layout has no copy button.

`ui.statistics.enabled` set to `false` removes the hold, the code and the panel. It does not change `qoe.enabled`, and
`qoe.enabled` does not change it. The same applies during an ad break and in a player narrower than 240 CSS pixels.
An application opens and closes the panel with the `statsVisible` property. The `statistics-code`, `stats`,
`stats-close-button` and `stats-copy-button` parts style the screen and the panel.

## Accessibility

Every control is a native button or range input with an accessible name from the shared catalogue. The seek bar and
volume slider use the machine's value text as `aria-valuetext`. The announcements the machine queues are spoken once
each, in a polite region (`announce.play`, `announce.pause`, `announce.seeked`, `announce.ad_started`) or an
assertive one (`announce.error`). Menus use the roles above and focus follows the highlighted row. Motion follows
[`ui.motion.reduce`](../reference/settings/ui.md#ui.motion.reduce). With `platform`, the default, the controls stop
fading under `prefers-reduced-motion`. With `always`, the element marks its root `data-motion="reduced"`, sets the
short, medium and long motion durations to the instant token inside its Shadow DOM and stops the fade, whatever the
system preference. With `never`, it marks the root `data-motion="full"` and keeps the fade. The token stylesheet still
follows the page's own motion context, so a page that wants motion under a reduced-motion system preference also sets
`data-lux-motion="full"` on `:root`. The element reads the setting each time the machine's modes change, which
includes every time the controls show or hide.

The player frame is a `<div>`. Its shadow root has a default slot for inline playback and a native `<dialog>`
with a named slot for pseudo-fullscreen. Entering pseudo-fullscreen assigns the player root to the named slot and
opens the dialog. Assistive technology then announces a dialog named with the localised player label from the
shared catalogue. Closing the dialog returns the player root to the default slot. The root and its video keep
their DOM parents through both transitions, so playback can continue. The `frame` CSS part styles the inline
frame or the open dialog, whichever is visible.

## Interface strings

`web/ui_format.mjs` formats the shared catalogue's ICU subset (`plural` and `select`, with `#`) with `Intl.PluralRules`.
`tools/ui/generate_catalogue.py` writes the catalogue to `web/generated/ui_strings.mjs`, beside the other platform
outputs. The element chooses the locale from `lang`, then the browser language, and falls back to English.

## Tests

- `web/lux_player_element.test.mjs` (CTest `web_player_element_test`) checks that the stylesheet holds no literal
  colour or length, that every `var(--lux-…)` it uses is a generated token, that the icons are the shared icons, that
  every setting it reads is in the schema, that the element creates no timer and that it reads playback state only for
  the statistics overlay and its public getters.
- `web/theme_motion.test.mjs` (CTest `web_theme_motion_test`) checks easing, keyframe values, outlines and the CSS
  written for each property.
- `tools/site/scripts/theme-animation.browser.test.mjs` samples every primitive at fixed times in Chromium and WebKit
  under a strict content security policy, against values computed from the resolved form. It measures interface and
  video presentation cadence with twelve animated icons over a 1920 by 1080, 60 fps clip generated by FFmpeg when
  `LUX_THEME_ANIMATION_CADENCE=1`. It also measures the cost of the script morph and plays the Laser theme on the built engine.
- `web/ambient_fill.test.mjs` (CTest `web_ambient_fill_test`) covers the working size and blur radius, the reading of
  a filter stack, the sampling and fading schedule, every fallback condition and a protected load between clear ones,
  with a fake clock and a fake renderer. It also covers each result of an effect registration, the parameter slots,
  and, against a recording WebGL context, the single blended pass of an effect, its program cache and the fallback for
  a shader that does not build or declares the uniforms differently.
- `tools/site/scripts/ambient-fill.browser.test.mjs` draws the fill with real WebGL over both outputs under
  `default-src 'self'` and reads the composited pixels, in Chromium and WebKit in CI. `LUX_BROWSER` selects the engine.
  It runs the colour pass against `test/fixtures/video_filter_vectors.json`, and it draws the letterbox of every
  operation against `test/fixtures/video_filter_parity.json`, which the desktop presenters are held to as well
  (`AmbientFilterParityTest`). The box in that file equals the working image, so the vignette and the noise land on the
  same pixels in both. For registered effects it reads the letterbox with the effect registered, with a translucent
  result, and with the fallback drawn because the effect is unregistered, asks for a second pass, lacks a theme
  parameter or does not compile. It also checks that registering an effect filters a paused picture again.
- `web/glass_surface.test.mjs` (CTest `web_glass_surface_test`) covers the reading of a glass stack, the blur radius,
  the noise layer and every reason to be solid, with a fake document.
- `tools/site/scripts/glass-surface.browser.test.mjs` draws every case of `test/fixtures/video_filter_parity.json` as
  glass in Chromium and reads the pixels, so glass and the desktop presenters are held to the same values. `opacity`
  is the exception: on glass it lets the unfiltered backdrop through.
- `web/presentation.test.mjs` (CTest `web_presentation_test`) drives `PresentationController` against a fake document,
  frame and video: mode selection, scroll lock and restore, the orientation lock for each value and for phones and
  other devices, the rotate hint, picture-in-picture and automatic entry, and the one resize event per transition.
- The Web MSE conformance workflow runs `tools/site/scripts/mse-playback.safari.test.mjs` in Safari on macOS and
  on the iPad and iPhone simulators. Trusted input opens and closes element fullscreen with the Lux controls and
  a caption on macOS and iPad. On iPhone `auto` enters native video fullscreen; the tests also verify that the
  explicit pseudo-fullscreen dialog covers the viewport and restores the page's scroll position and styles.
  A refused transition fails the test with Safari's error when available and the job collects the screenshot
  and element state.
- `web/theme_values.test.mjs` (CTest `web_theme_values_test`) covers the colour and token values, the context and
  gamut choice, the clock texts, the growing item of a row and the elements an icon may contain.
- `tools/site/scripts/player-element-theme.browser.test.mjs` runs the element on the real `wasm-release` module. It
  compares the rows of each official layout, the default theme's colours with the generated token stylesheet, a strict
  content security policy, a Display P3 screen, page overrides and `page-tokens`. It checks that the Laser theme's
  glass dock blurs the picture and turns solid for high contrast, reduced transparency and protected media. It
  checks that controls fit at desktop, phone and TV sizes and that the centre controls move as the player resizes.
  It also switches an idle player between every ordered pair of official themes, compares each result with a newly
  loaded player, and times a switch of 400 properties with 200 elements. Each player retains two parsed token
  style sheets for recent palettes whose values fit the restricted declaration syntax and which use no bundled
  fonts. Returning to those declarations reuses the style sheet, including when a new UI frame carries the values.
  Values such as quoted font families use individual CSS property setters. A strict content security policy case
  checks style sheet reuse and eviction, removal of old properties, and isolation of token values.
  The limit is 8 ms on a shared runner, and `LUX_THEME_SWITCH_STRICT=1` applies the 1 ms reference-machine budget.
  For bundled fonts the test
  replaces the `theme_fonts` section with a real font and checks, under `default-src 'none'`, that Chromium draws
  the time with it. It changes a later family of the page font, which leaves the probe's size alone, and moves the
  element into an inline frame's document and back.
- The `switching themes during WebCodecs playback` case of
  `tools/site/scripts/player-element-engine.browser.test.mjs` switches three times while a stamped clip plays and
  gives the [evidence log](playback-evidence.md) to the checker: no seek, no restart of the source, no waiting or
  stall, and `currentTime` never goes back. `LUX_THEME_SWITCH_STRICT=1` also requires all 50 frames once and in order
  with none dropped.
- `tools/site/scripts/player-element-theme-a11y.browser.test.mjs` audits every official theme and every layout of each
  class on desktop, phones 360 and 412 CSS pixels wide, and TV. It loads a stream with two audio and two subtitle
  tracks using the real `wasm-release` module. In the dark and light schemes it runs axe on the main controls, the
  settings menu and its submenus, statistics, pseudo-fullscreen and the return to inline, a load error, live HLS,
  and the ad countdown and skippable states. Every axe violation fails the audit. Every control and settings
  entry has a name, stays inside the player and is not covered. The buttons of the bar must have the exact size that the
  spacing of the theme gives, the live badge that height and at least that width, the rows and headers of a panel the exact height of its style, and everything else is at
  least `target.minimum` wide and high for the density. The only exception to the 24-pixel minimum is the 21-pixel
  pointer seek target in Laser and Beam. `Tab` reaches every enabled control and
  shows a focus outline, and on TV the arrow keys reach every control in the standard playback state. The audit
  also checks the hit target and accessible name of the live badge and the enabled Skip ad button.
- `web/theme_fonts.test.mjs` (CTest `web_theme_fonts_test`) covers the registration, release and rejection of bundled
  font faces, and the different names that two copies of the module give.
- `tools/site/scripts/player-element-theme-golden.browser.test.mjs` compares screenshots of every official theme in
  the desktop, phone and TV frame sizes, dark and light, with the images under `test/web/theme_golden`. See
  [Theme screenshots](#theme-screenshots).
- `web/timecode.test.mjs` (CTest `web_timecode_test`) covers the digit measurement, the segments and the width of the
  time with and without cells.
- `web/swipe_gesture.test.mjs` (CTest `web_swipe_gesture_test`) covers the slide recogniser's distance, direction,
  arming and cancellation.
- `web/ui_format.test.mjs` (CTest `web_ui_format_test`) covers the formatter, locale resolution and every catalogue
  message in every locale.
- `tools/site/scripts/player-element.browser.test.mjs` drives the element in headless Chromium against a fake player
  and a fake UI (`tools/site/scripts/fake-ui.mjs`) that serves sections and records the intents and keys it receives:
  attribute reflection, layout choice, controls, the seek bar and its drags, the frame loop with no section reads,
  keys with the setting on and off, focus in both directions, the settings menu, announcements, the modes, fullscreen
  in all three modes, an iPhone profile with the rotate hint, the orientation lock, picture-in-picture and its
  automatic entry,
  the host page font and the constant width of the time display from `0:00` to `59:59` with a font that has tabular
  figures and with one whose `GSUB` table is stripped, token restyling, `::part()` styling, slots, registered controls and their replay, localisation and detaching. `LUX_BROWSER` selects Firefox or WebKit
  locally. Chromium compares screenshots of Arabic and Hebrew track menus and the controls in both direction
  modes against `test/web/ui_rtl/`. Run the element tests with `LUX_UPDATE_RTL_GOLDENS=1` to record them.
- `tools/site/scripts/player-element-golden.browser.test.mjs` feeds the `view_model` of every file in
  `test/umbra/ui/golden/` to the element and compares its ARIA snapshot with the recorded one in
  `test/web/ui_aria/`, so every machine state has a web rendering under test. `LUX_UPDATE_ARIA=1` records the
  snapshots again after an intended change.
- `tools/site/scripts/player-element-axe.browser.test.mjs` injects axe-core 4.14.1, a pinned test-only dependency of
  `tools/site` (decision 90), and scans the element's shadow tree for every golden scenario on the desktop layout,
  and for the menu, error, ad and focus scenarios on the mobile and `tv` layouts. Reduced motion is on so no
  transition colours are measured. A violation of serious or critical impact fails the test, and a control case
  strips a button's name to show that the scan reaches the shadow tree. Keyboard and remote operation stay with
  the element tests above, because axe checks markup, not behaviour. `LUX_BROWSER` selects Firefox or WebKit
  locally; CI runs it in Chromium.
- `tools/site/scripts/player-element-engine.browser.test.mjs` runs the element on the real `wasm-release` module and
  an HLS stream with two audio tracks and two renditions (`test/fixtures/web/hls_menu/`): the settings menu lists audio
  and quality and a choice changes the selection, clicks and keys play, pause, mute and seek, the seek bar follows,
  arrow keys reach the six shared playback controls on the `tv` layout, a failing stream shows the error panel,
  and a long spinner delay keeps the spinner away. The desktop browser cases also check that a compact player with TV
  density keeps the toolbar inside the player and the focused Speed option visible as remote navigation wraps through
  the menu. With keyboard shortcuts and picture-in-picture off, the remote cases use Enter for play, pause, mute
  and element fullscreen. They check that the seek and volume sliders respond to arrows and retain
  focus, including when the volume returns to its starting level. The tests choose an alternate audio track and
  a manual video quality in a 140 px player using a TV remote or phone taps. They reopen each submenu and check
  the new selection.
  The H.264/AAC fixture for these cases lives in `test/fixtures/web/hls_controls/`. Run its `generate.sh` script
  with the fixture directory as its argument to regenerate the media. Other cases confirm that focus follows
  the browser's tab order when leaving Settings in either direction.
  Two more cases run on `test/fixtures/web/hls_switch` (one-second
  segments) and judge a quality or language chosen in the menu while playing by what the element shows and plays, see
  [the web port tests](web-port.md#tests). It needs `LUX_TEST_WASM_BINDINGS=1`.
  When the Chromium quality-switch case fails, `LUX_MSE_TRACE_DIR` receives `chromium-quality-switch.json`.
  Compare consecutive samples around the width change. A jump in the presented-frame counter shows callbacks
  the page missed. An increase in the dropped-frame counter shows that the browser reported drops in that
  interval. Dropped frames have no individual timestamp in the report.
- The Web MSE conformance matrix starts with a `<lux-player>` with `src` and `controls` before custom element
  registration. Attaching the SDK player starts the load. The cases play progressive MP4, HLS TS, HLS fMP4, and DASH
  in Chromium, Firefox, WebKit, and Chrome on Android. They check playback from the visible Play button and require
  the element to forward the SDK's `playing` and `ended` events.
- The same engine suite compares screenshots of the fullscreen button and a WebVTT cue against captures with each
  overlay made transparent. On Android, it taps to enter element fullscreen, verifies the landscape lock, and taps
  Play/Pause before checking that exit restores portrait. The Chromium picture-in-picture case uses the TV arrows and
  Enter to enter the browser's picture-in-picture window, where the MSE video keeps playing. The inline controls
  return on exit. A separate case checks that entering PiP with an active WebVTT cue populates one native track and
  hides the inline caption. On exit Lux turns off the native track and restores one inline caption. The case
  checks the track and page overlay. Issue #354 tracks visual verification of the floating window.
- The WebKit engine suite taps the fullscreen control in an iPhone emulation profile and checks that automatic
  selection prefers native video even when element fullscreen is available. It also checks the modal frame against
  the viewport for explicit pseudo-fullscreen. The fixture
  supplies non-zero values for the four safe-area inputs because the emulator reports zero. It then checks the
  player and control geometry, and verifies that exit restores the inline presentation, scroll position, and
  scroll declarations.
- In 140 px phone embeds, Chromium and WebKit tests tap to turn a sidecar WebVTT track on and off, and check that
  the caption appears and disappears. A Chromium test taps to enter native picture-in-picture, checks that playback
  continues there, and uses the restored inline Pause button after exit.
- `player-element.browser.test.mjs` also covers the caption layer in the element: cues are painted only while a track
  shows, sit above the controls while the chrome is visible, and stop with picture-in-picture suspension and detaching.
  The layer itself is tested in `caption-layer.browser.test.mjs`.
- `player-element.browser.test.mjs` also covers the video fit: `modes.video_fit` sets `data-fit` on the root and the
  `object-fit` of the video, the canvas and the poster. The canvas path is tested in `video-fit.browser.test.mjs`.
- `player-element.browser.test.mjs` also covers the video fill: `modes.video_fill_color` sets `--lux-video-fill` on the
  root, which paints the box behind the picture, and a value that is neither a token reference nor a hex colour leaves
  it unset. The canvas path is tested in `video-fill.browser.test.mjs`.
- `tools/web/types` compiles a consumer of the declarations.

## Theme screenshots

Each frame runs the element on the real `wasm-release` module, which resolves the theme and its layout. The shared
fixture `test/fixtures/themes/golden_state.json` pauses playback halfway through a partly buffered stream with one
caption. A flat colour stands in for the picture.

To keep the geometry comparable across macOS and Linux, a generated font gives the characters fixed metrics, and
each text run appears as a bar in its own colour. The ARIA snapshots and unit tests cover the strings.

A frame fails when more than 48 pixels differ by more than 24 on any channel, or when the mean channel difference
exceeds 0.5. A pixel mismatch writes the rendered frame and a `.diff.png` with the differing pixels in red to
`build/web-theme-golden`, which the CI job uploads. Changing the played seek bar colour in the resolved Inline dark
scheme must fail all three of its comparisons while the other fifteen comparisons pass.

Build the Wasm bindings, then run the browser test in recording mode after an intended change:

```sh
cmake --preset wasm-release
cmake --build --preset wasm-release --target lux_web_bindings
LUX_UPDATE_GOLDENS=1 LUX_TEST_WASM_BINDINGS=1 node tools/site/scripts/player-element-theme-golden.browser.test.mjs
```

Review every changed image before committing it.

## Not yet covered

- Theme animations of a captions button, a seek knob and a time preview, none of which the element draws.
- Document Picture-in-Picture for the WebCodecs path, and real-device checks of pseudo-fullscreen and automatic picture-in-picture.
- Cue markers from loaded caption tracks.
