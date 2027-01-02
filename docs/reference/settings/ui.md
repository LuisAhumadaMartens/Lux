# Settings: ui

> **Generated file. Do not edit.** This page is generated from `settings/schema/*.toml` by `tools/settings/generate.py`. Change the schema and run `python3 tools/settings/generate.py`; hand edits are overwritten and fail the drift check.

94 settings in the `ui` namespace. See the [settings reference index](README.md).

<a id="ui.compact.ad_actions"></a>

## `ui.compact.ad_actions`

Keep player-owned ad actions in one row and show Skip as text.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.compact.messages"></a>

## `ui.compact.messages`

Use compact notices, reconnecting text and a fixed error details heading.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.compact.reconnect_bar_bottom_px"></a>

## `ui.compact.reconnect_bar_bottom_px`

Bottom inset of the reconnecting label when a compact player places it in the control row.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `22` |
| Range | `0` to `64` |
| Unit | `px` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.compact.reconnect_in_bar"></a>

## `ui.compact.reconnect_in_bar`

Show reconnecting text in the space between the controls.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.compact.replay"></a>

## `ui.compact.replay`

Use centred Replay and hide the seek line and control glass at the end of playback.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.compact.settings_menu"></a>

## `ui.compact.settings_menu`

Use narrower settings categories and align the sheet or drawer heading with Close.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.compact.statistics"></a>

## `ui.compact.statistics`

Use larger text in the small statistics panel and give later rows the full width in narrow players.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.compact.touch_seek_captions"></a>

## `ui.compact.touch_seek_captions`

Hide subtitles during a touch seek in a narrow player.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.controls.auto_hide_ms"></a>

## `ui.controls.auto_hide_ms`

Inactivity before the controls hide. Zero stops them hiding on their own. The default of 3000 ms follows #97.

| Field | Value |
|-------|-------|
| Type | `duration` |
| Default | `3000` |
| Range | `0` to `9223372036854775807` |
| Unit | `ms` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.controls.auto_hide_touch_ms"></a>

## `ui.controls.auto_hide_touch_ms`

Inactivity before the controls hide after touch, and in the mobile layout until the first input. Zero uses `ui.controls.auto_hide_ms`.

| Field | Value |
|-------|-------|
| Type | `duration` |
| Default | `0` |
| Range | `0` to `9223372036854775807` |
| Unit | `ms` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.controls.auto_hide_tv_ms"></a>

## `ui.controls.auto_hide_tv_ms`

Inactivity before the controls hide after a remote control, and in the television layout until the first input. Zero uses `ui.controls.auto_hide_ms`.

| Field | Value |
|-------|-------|
| Type | `duration` |
| Default | `0` |
| Range | `0` to `9223372036854775807` |
| Unit | `ms` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.controls.captions_button"></a>

## `ui.controls.captions_button`

A subtitles button in the control bar, filled while subtitles show. It appears when the video has a subtitle or caption track.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.controls.centre_play"></a>

## `ui.controls.centre_play`

The large play button in the middle of a paused video. With touch it also pauses while the controls show.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"none"` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

| Value | Meaning |
|-------|---------|
| `none` | No button. |
| `bare` | The icon alone. |
| `disc` | The icon on a translucent disc. |
| `glass` | The icon on a disc of glass. |

<a id="ui.controls.glass"></a>

## `ui.controls.glass`

Shape of the glass behind the bottom controls, for a theme that puts them on glass. `inset` and `awake` need `ui.controls.spacing.gap_px`.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"full"` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

| Value | Meaning |
|-------|---------|
| `full` | The glass fills the width of the player. |
| `inset` | The glass is a rounded panel with a margin around it. |
| `awake` | As `inset`, and the glass appears only while the pointer is near the controls. |

<a id="ui.controls.hidden"></a>

## `ui.controls.hidden`

Built-in controls to hide. The empty default hides none.

| Field | Value |
|-------|-------|
| Type | `string_list` |
| Default | `[]` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

<a id="ui.controls.idle"></a>

## `ui.controls.idle`

What remains of the control layer after the controls auto-hide.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"hidden"` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

| Value | Meaning |
|-------|---------|
| `hidden` | Hide the whole control layer, track included, when the controls hide. |
| `progress` | Keep the progress track visible when the controls hide. |

<a id="ui.controls.main_action"></a>

## `ui.controls.main_action`

Where the main action appears in a pair of buttons.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"end"` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

| Value | Meaning |
|-------|---------|
| `end` | Place the main action at the reading end. |
| `start` | Place the main action at the reading start. |

<a id="ui.controls.order"></a>

## `ui.controls.order`

Order of built-in controls within their slots. The empty default keeps the built-in order.

| Field | Value |
|-------|-------|
| Type | `string_list` |
| Default | `[]` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

<a id="ui.controls.quality_menu"></a>

## `ui.controls.quality_menu`

How the themed settings panel draws the quality levels.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"list"` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

| Value | Meaning |
|-------|---------|
| `list` | One row for each quality level. |
| `bars` | One bar for each quality level, from the lowest to the highest, with what plays now written under them. |

<a id="ui.controls.rtl_layout"></a>

## `ui.controls.rtl_layout`

Layout of playback controls in right-to-left locales.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"mirror"` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

| Value | Meaning |
|-------|---------|
| `mirror` | Mirror the control bar, timeline and menus. |
| `menus-only` | Mirror menus and keep the control bar and timeline left to right. |

<a id="ui.controls.seek_step_ms"></a>

## `ui.controls.seek_step_ms`

Keyboard and D-pad seek step. The default of 5000 ms follows #97. Ports may supply a different port default.

| Field | Value |
|-------|-------|
| Type | `duration` |
| Default | `5000` |
| Range | `1` to `9223372036854775807` |
| Unit | `ms` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

<a id="ui.controls.shadows"></a>

## `ui.controls.shadows`

Whether icons, the time, the played line and the knob have a soft shadow that keeps them readable on a bright picture.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.controls.skip_feedback"></a>

## `ui.controls.skip_feedback`

What a skip by the arrow keys or a double tap shows.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"icon"` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

| Value | Meaning |
|-------|---------|
| `icon` | The icon of the theme's seek animation, and nothing when the theme has none. |
| `number` | The seconds skipped as a large signed number beside the big play button. |
| `arrow` | A round arrow with the seconds skipped inside it, turning a little on each skip. |

<a id="ui.controls.spacing.bottom_px"></a>

## `ui.controls.spacing.bottom_px`

Distance in logical pixels from the bottom of the player to the controls.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `0` |
| Range | `0` to `256` |
| Unit | `px` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.controls.spacing.button_gap_px"></a>

## `ui.controls.spacing.button_gap_px`

Gap in logical pixels between neighbouring buttons. Zero uses `ui.controls.spacing.gap_px`. Where the pointer targets of two buttons would overlap, they meet in the middle of the gap.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `0` |
| Range | `0` to `256` |
| Unit | `px` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.controls.spacing.captions_px"></a>

## `ui.controls.spacing.captions_px`

Distance in logical pixels from the bottom of the player to the captions while the controls show. Zero keeps captions directly above the controls.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `0` |
| Range | `0` to `256` |
| Unit | `px` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.controls.spacing.gap_px"></a>

## `ui.controls.spacing.gap_px`

Gap in logical pixels between the items of a control row at the bottom of the player. Zero keeps the spacing of the design tokens and ignores the other `ui.controls.spacing` settings.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `0` |
| Range | `0` to `256` |
| Unit | `px` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.controls.spacing.row_gap_px"></a>

## `ui.controls.spacing.row_gap_px`

Gap in logical pixels between two control rows.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `12` |
| Range | `0` to `256` |
| Unit | `px` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.controls.spacing.side_px"></a>

## `ui.controls.spacing.side_px`

Distance in logical pixels from the sides of the player to the controls.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `0` |
| Range | `0` to `256` |
| Unit | `px` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.controls.touch_menu_cover_below_px"></a>

## `ui.controls.touch_menu_cover_below_px`

Exclusive landscape width at which a touch panel or sheet stops covering the playback controls. Zero disables this touch treatment.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `800` |
| Range | `0` to `4096` |
| Unit | `px` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.controls.touch_menu_inset_px"></a>

## `ui.controls.touch_menu_inset_px`

Vertical inset for a landscape touch panel or sheet while it covers the controls. A full-width menu adds the two insets below the menu to leave the picture visible.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `10` |
| Range | `0` to `256` |
| Unit | `px` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.controls.volume_direction"></a>

## `ui.controls.volume_direction`

The direction in which the volume slider opens.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"sideways"` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

| Value | Meaning |
|-------|---------|
| `sideways` | To the right of the mute button, or to its left in a mirrored bar. What is in the way slides over. |
| `upwards` | Above the mute button. Small players, ads, a bar with a live seek line on its own row, and players without the height open it sideways instead. |

<a id="ui.controls.volume_side"></a>

## `ui.controls.volume_side`

The side of the control bar that holds the volume.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"layout"` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

| Value | Meaning |
|-------|---------|
| `layout` | The mute button stays where the theme's layout puts it, which in the official themes is the right group of the bar. |
| `beside_play` | The mute button and its slider sit in the left group, straight after play and pause. |

<a id="ui.controls.volume_step"></a>

## `ui.controls.volume_step`

Keyboard volume step as a fraction of full scale. The default of 0.05 follows #97.

| Field | Value |
|-------|-------|
| Type | `double` |
| Default | `0.05` |
| Range | `0.0` to `1.0` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

<a id="ui.double_tap_seek.devices"></a>

## `ui.double_tap_seek.devices`

Enable a one-step seek for the selected device classes. Touch uses a double tap in the outer 35% on either side of the picture. A mouse double-click uses either half. An empty list disables the gesture.

| Field | Value |
|-------|-------|
| Type | `string_list` |
| Default | `["touch"]` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

| Value | Meaning |
|-------|---------|
| `touch` | Touch input on any device, including a touchscreen desktop. |
| `phone` | A phone. |
| `tablet` | A tablet. |
| `desktop` | A desktop or laptop. |
| `tv` | A television with positional input. |

<a id="ui.double_tap_seek.enabled"></a>

## `ui.double_tap_seek.enabled`

Whether a double tap on the left or right half of a touch screen seeks by the seek step. The default is on, offered on touch platforms only, following ADR-0028 and the maintainer default recorded for #97.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Android, iOS, iPadOS |
| Mutability | Live |
| Audience | End user |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

<a id="ui.error.details"></a>

## `ui.error.details`

Whether the error panel offers More details: the error name and reason, and what Lux recorded of the server reply, the server origin, the attempts and the codec. Off by default, and never offered for an error without recorded details.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

<a id="ui.focus.style"></a>

## `ui.focus.style`

How keyboard focus is drawn on a computer.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"fill"` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

| Value | Meaning |
|-------|---------|
| `fill` | Fill the focused control with white and use dark ink. |
| `ring` | Draw a two-pixel outline around the focused control. |

<a id="ui.fullscreen.lock_orientation"></a>

## `ui.fullscreen.lock_orientation`

Orientation lock requested in fullscreen on phones. The default follows the video shape. Set to none to leave orientation to the device and its rotation lock. A phone is a device whose primary pointer is coarse and whose shorter screen side is under 600 CSS pixels. Tablets, desktops and televisions are never locked. Where the platform has no lock or refuses it, the orientation is left alone.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"content"` |
| Platforms | Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

| Value | Meaning |
|-------|---------|
| `none` | Turn off the player orientation lock and leave rotation to the device and its rotation lock. |
| `landscape` | Lock landscape in fullscreen on phones, whatever the video shape. |
| `content` | Lock landscape for a landscape or square video and portrait for a portrait video, on phones. |

<a id="ui.fullscreen.mode"></a>

## `ui.fullscreen.mode`

Fullscreen presentation preference. Auto prefers element fullscreen, then native video on phones, then pseudo-fullscreen where supported. Client-side ad controls require a page-owned surface.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"auto"` |
| Platforms | Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

| Value | Meaning |
|-------|---------|
| `auto` | Select the platform fullscreen mode. |
| `element` | Prefer element fullscreen. |
| `pseudo` | Prefer pseudo-fullscreen. |
| `native_video` | Prefer native video fullscreen where allowed. |

<a id="ui.fullscreen.swipe_gesture"></a>

## `ui.fullscreen.swipe_gesture`

Lets a touch slide on the picture enter fullscreen on release (up) or leave it (down). The picture follows the finger in the useful direction. With reduced motion the gesture works without moving the picture. On macOS the gesture works with or without reduced motion. Off by default. Other directions leave page scrolling available.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | macOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

<a id="ui.keyboard_shortcuts.enabled"></a>

## `ui.keyboard_shortcuts.enabled`

Whether the web player handles its single-key shortcuts for playback, seeking, volume, mute and captions while it has focus. Native control keys such as Space on a focused button always work.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Web |
| Mutability | Live |
| Audience | End user |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

<a id="ui.layout.desktop"></a>

## `ui.layout.desktop`

Selects a named layout that serves the desktop class. An empty value selects the active theme's desktop default.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `""` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |

<a id="ui.layout.mobile"></a>

## `ui.layout.mobile`

Selects a named layout that serves the mobile class. An empty value selects the active theme's mobile default.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `""` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |

<a id="ui.layout.tv"></a>

## `ui.layout.tv`

Selects a named layout that serves the television class. An empty value selects the active theme's television default.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `""` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |

<a id="ui.motion.reduce"></a>

## `ui.motion.reduce`

Whether the player's controls fade, slide and animate, or change state at once. Reduced motion sets every motion duration token to zero.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"platform"` |
| Platforms | Linux, macOS, Web |
| Mutability | Live |
| Audience | End user |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

| Value | Meaning |
|-------|---------|
| `platform` | Follow the system's reduced motion preference. |
| `always` | Always reduce motion, whatever the system preference. |
| `never` | Never reduce motion, whatever the system preference. |

<a id="ui.now_playing.enabled"></a>

## `ui.now_playing.enabled`

Publishes the title, position and rate to the system Now Playing surface and handles its remote commands where the platform has one.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Android, iOS, iPadOS, macOS, tvOS |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

<a id="ui.pip.auto_enter"></a>

## `ui.pip.auto_enter`

Requests picture-in-picture when playback is backgrounded where the platform supports automatic entry.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | Android, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

<a id="ui.pip.enabled"></a>

## `ui.pip.enabled`

Allows picture-in-picture where the platform supports it.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Android, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

<a id="ui.pip.mirror_captions"></a>

## `ui.pip.mirror_captions`

Mirrors captions to the platform while the caption overlay is suspended in picture-in-picture.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Android, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

<a id="ui.progress.ad_marks"></a>

## `ui.progress.ad_marks`

How the progress track marks its ad breaks. `dot` needs `ui.progress.rest_height_px`.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"block"` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

| Value | Meaning |
|-------|---------|
| `block` | Each break is a block on the track, as wide as the break. |
| `dot` | Each break to come is a dot in a gap in the track. The dot and its gap go away once the break has passed. |

<a id="ui.progress.awake_height_px"></a>

## `ui.progress.awake_height_px`

Height in logical pixels of the awake progress track. Zero uses the resting height.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `0` |
| Range | `0` to `64` |
| Unit | `px` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.progress.knob"></a>

## `ui.progress.knob`

When the progress track shows its knob.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"always"` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `required` |
| Owned by the theme | yes |

| Value | Meaning |
|-------|---------|
| `always` | Show the knob whether or not the track is awake. |
| `awake` | Show the knob only while the track is awake. |
| `never` | Hide the knob except during touch scrubbing or TV seek focus on styled tracks. |

<a id="ui.progress.near_opacity"></a>

## `ui.progress.near_opacity`

Opacity of the unplayed track while the pointer is in the lower third of the player, outside the track.

| Field | Value |
|-------|-------|
| Type | `double` |
| Default | `0.2` |
| Range | `0.0` to `1.0` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.progress.preview"></a>

## `ui.progress.preview`

What the progress track previews at the pointer or scrub position.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"time"` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `required` |
| Owned by the theme | yes |

| Value | Meaning |
|-------|---------|
| `none` | Show no preview while scrubbing or hovering. |
| `time` | Show the target time. |
| `thumbnail` | Show a thumbnail with the target time. |

<a id="ui.progress.proximity_px"></a>

## `ui.progress.proximity_px`

Distance in logical pixels from the progress track within which the pointer wakes it when `ui.progress.wake` is `proximity`.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `24` |
| Range | `0` to `512` |
| Unit | `px` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.progress.rest"></a>

## `ui.progress.rest`

How the progress track looks while it is not awake.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"buffered"` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `required` |
| Owned by the theme | yes |

| Value | Meaning |
|-------|---------|
| `hidden` | Draw no track while it is at rest. |
| `line` | Draw the track line without the buffered range while it is at rest. |
| `buffered` | Draw the track line with the buffered range while it is at rest. |

<a id="ui.progress.rest_height_px"></a>

## `ui.progress.rest_height_px`

Height in logical pixels of the progress track at rest or with the pointer near. Zero keeps the existing progress rendering.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `0` |
| Range | `0` to `64` |
| Unit | `px` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.progress.rest_opacity"></a>

## `ui.progress.rest_opacity`

Opacity of the unplayed track at rest when a resting height is set. The played line keeps its full strength.

| Field | Value |
|-------|-------|
| Type | `double` |
| Default | `0.0` |
| Range | `0.0` to `1.0` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.progress.segments"></a>

## `ui.progress.segments`

Whether the progress track is split into segments.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"none"` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `required` |
| Owned by the theme | yes |

| Value | Meaning |
|-------|---------|
| `none` | Draw one continuous track. |
| `chapters` | Split the track at chapter boundaries. |

<a id="ui.progress.show_buffered"></a>

## `ui.progress.show_buffered`

Whether a track with a custom resting height draws the buffered range in states that show it.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.progress.wake"></a>

## `ui.progress.wake`

What wakes the progress track from its resting look. On touch and television layouts, where no pointer hovers, a track that wakes on hover or proximity is awake whenever the controls are visible.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"always"` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `required` |
| Owned by the theme | yes |

| Value | Meaning |
|-------|---------|
| `always` | The track is always awake while it is shown. |
| `hover` | The track wakes while the pointer is over it. |
| `proximity` | The track wakes while the pointer is within `ui.progress.proximity_px` of it. |

<a id="ui.scroll_on_line"></a>

## `ui.scroll_on_line`

Whether a trackpad or mouse wheel on the seek line or volume control moves that control. A disallowed line leaves scrolling to the page. A touchscreen finger scroll always controls both lines. Defaults to both.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"both"` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |

| Value | Meaning |
|-------|---------|
| `both` | Scrolling on the seek line seeks, and scrolling on the volume control changes the volume. |
| `seek` | Scrolling on the seek line seeks. |
| `volume` | Scrolling on the volume control changes the volume. |
| `none` | Scrolling on either control remains page scrolling. |

<a id="ui.seek_on_horizontal_scroll"></a>

## `ui.seek_on_horizontal_scroll`

Legacy scrolling option. When explicitly set, true maps to `ui.scroll_on_line = both` and false maps to `ui.scroll_on_line = volume`. Use `ui.scroll_on_line` for new applications.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

<a id="ui.size.aspect_ratio"></a>

## `ui.size.aspect_ratio`

The preferred aspect ratio as two integers from 1 to 10000 separated by a colon. In dynamic sizing it is the placeholder that holds the space before the first frame.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `"16:9"` |
| Format | Two integers from 1 to 10000 separated by a colon |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |

<a id="ui.size.dynamic.follow_ads"></a>

## `ui.size.dynamic.follow_ads`

Whether an ad break may change the preferred ratio in dynamic sizing. Off by default so that ad breaks never resize the page.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |

<a id="ui.size.dynamic.max_aspect_ratio"></a>

## `ui.size.dynamic.max_aspect_ratio`

The widest ratio that dynamic sizing may prefer, as two integers separated by a colon. An empty value leaves it unbounded. A maximum narrower than the minimum is ignored.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `""` |
| Format | Two integers from 1 to 10000 separated by a colon, or an empty string for an unbounded ratio |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |

<a id="ui.size.dynamic.min_aspect_ratio"></a>

## `ui.size.dynamic.min_aspect_ratio`

The narrowest ratio that dynamic sizing may prefer, as two integers separated by a colon. An empty value leaves it unbounded. A minimum wider than the maximum is ignored.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `""` |
| Format | Two integers from 1 to 10000 separated by a colon, or an empty string for an unbounded ratio |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |

<a id="ui.size.mode"></a>

## `ui.size.mode`

Whether the preferred aspect ratio of the player box is configured or follows the picture. The host's own width and height always win; the ratio only applies where the host leaves one dimension free. Full screen and picture-in-picture ignore it.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"fixed"` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |

| Value | Meaning |
|-------|---------|
| `fixed` | The preferred aspect ratio is ui.size.aspect_ratio. |
| `dynamic` | The preferred aspect ratio follows the picture, latched for each content item and limited by the dynamic bounds. |

<a id="ui.spatial_navigation"></a>

## `ui.spatial_navigation`

Arrow-key focus navigation between player controls, for TV remotes that deliver arrow and Enter keys.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"auto"` |
| Platforms | Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

| Value | Meaning |
|-------|---------|
| `auto` | Enable arrow-key focus navigation when no fine pointer such as a mouse is detected. |
| `on` | Always move focus between controls with the arrow keys. |
| `off` | Never use arrow-key focus navigation; arrow keys seek and change the volume. |

<a id="ui.spinner.delay_ms"></a>

## `ui.spinner.delay_ms`

Delay before the buffering spinner appears. The default of 500 ms follows #97.

| Field | Value |
|-------|-------|
| Type | `duration` |
| Default | `500` |
| Range | `0` to `9223372036854775807` |
| Unit | `ms` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.spinner.size_px"></a>

## `ui.spinner.size_px`

Width of the buffering spinner in logical pixels. Zero uses the size of the renderer. Small players draw a smaller one.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `0` |
| Range | `0` to `256` |
| Unit | `px` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.statistics.enabled"></a>

## `ui.statistics.enabled`

Whether playback statistics can be opened. When off there is no hold on the settings button, no code and no panel, whatever `qoe.enabled` says.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | End user |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

<a id="ui.surface.bottom_shade.height"></a>

## `ui.surface.bottom_shade.height`

Fraction of player height covered by the bottom shade. Zero keeps the existing control surface.

| Field | Value |
|-------|-------|
| Type | `double` |
| Default | `0.0` |
| Range | `0.0` to `1.0` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.surface.bottom_shade.near_strength"></a>

## `ui.surface.bottom_shade.near_strength`

Strength of the bottom shade while the pointer is near, as a fraction of the gradient opacity.

| Field | Value |
|-------|-------|
| Type | `double` |
| Default | `1.0` |
| Range | `0.0` to `1.0` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.surface.bottom_shade.rest_strength"></a>

## `ui.surface.bottom_shade.rest_strength`

Strength of the bottom shade at rest, as a fraction of the gradient opacity.

| Field | Value |
|-------|-------|
| Type | `double` |
| Default | `1.0` |
| Range | `0.0` to `1.0` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.surface.bottom_shade.smallest_height"></a>

## `ui.surface.bottom_shade.smallest_height`

Fraction of player height covered by the bottom shade in the smallest layout. Zero uses the regular shade height.

| Field | Value |
|-------|-------|
| Type | `double` |
| Default | `0.0` |
| Range | `0.0` to `1.0` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.surface.glass.enabled"></a>

## `ui.surface.glass.enabled`

Whether control surfaces draw as glass when the renderer supports it. Renderers that cannot draw glass use the solid surface.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |

<a id="ui.theme.id"></a>

## `ui.theme.id`

Selects the registered theme with this identifier. An empty value selects the build's default theme.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `""` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

<a id="ui.theme.options"></a>

## `ui.theme.options`

Theme option overrides as `name=value` entries. Options absent from the active theme are kept without applying them.

| Field | Value |
|-------|-------|
| Type | `string_list` |
| Default | `[]` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

<a id="ui.theme.publishers"></a>

## `ui.theme.publishers`

Allowed publisher identities when signatures are required. Each entry contains the issuer, a space, and the identifier. An empty list permits any verified publisher.

| Field | Value |
|-------|-------|
| Type | `string_list` |
| Default | `[]` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

<a id="ui.theme.signature"></a>

## `ui.theme.signature`

Signature policy used when selecting a theme. Invalid signatures cause rejection under either policy.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"optional"` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

| Value | Meaning |
|-------|---------|
| `optional` | Allow unsigned themes that otherwise pass validation. |
| `required` | Allow only embedded, verified, and Lux official themes. |

<a id="ui.theme.trust.max_age_days"></a>

## `ui.theme.trust.max_age_days`

Maximum trust snapshot age in days before verified and Lux official themes are reported as unverified. A value of 0 disables the age check.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `0` |
| Range | `0` to `9223372036854775807` |
| Unit | `days` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

<a id="ui.theme.trust.update_url"></a>

## `ui.theme.trust.update_url`

Location for trust snapshot updates. An empty value leaves fetching off.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `""` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

<a id="ui.time.mode"></a>

## `ui.time.mode`

Legacy clock mode for older theme manifests. The active theme supplies its own clock mode and can offer alternatives through its declared options.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"elapsed_total"` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `required` |
| Owned by the theme | yes |

| Value | Meaning |
|-------|---------|
| `elapsed_total` | Elapsed time and total duration. |
| `elapsed_remaining` | Elapsed time and time remaining. |
| `split_total` | Elapsed time at one end of the track and total duration at the other. |
| `split_remaining` | Elapsed time at one end of the track and time remaining at the other. |
| `remaining` | Time remaining only. |

<a id="ui.time.separator"></a>

## `ui.time.separator`

The mark between the two times when the time display shows both.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"slash"` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

| Value | Meaning |
|-------|---------|
| `slash` | A slash. |
| `bar` | A vertical bar. |
| `dot` | A dot at half height. |

<a id="ui.time.toggle"></a>

## `ui.time.toggle`

Legacy clock cycle for older theme manifests. The active theme declares the cycle, and an empty cycle makes its time display inert.

| Field | Value |
|-------|-------|
| Type | `string_list` |
| Default | `[]` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

<a id="ui.touch.picture_tap"></a>

## `ui.touch.picture_tap`

What a single touch tap on the picture does.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"controls"` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

| Value | Meaning |
|-------|---------|
| `controls` | Show or hide the controls. |
| `play_pause` | Play or pause the video. |

<a id="ui.touch.play_button"></a>

## `ui.touch.play_button`

Where Play and Pause appear after touch input.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"centre"` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |
| Owned by the theme | yes |

| Value | Meaning |
|-------|---------|
| `centre` | Use the centre button when space allows. |
| `bar` | Use the control bar when space allows. |
| `both` | Use both buttons when space allows. |

<a id="ui.tv.seek_step_ms"></a>

## `ui.tv.seek_step_ms`

Seek step for one left or right press on a television remote while the scrubber is focused. Holding the button repeats the step before the seek commits. Shared with the Google TV D-pad.

| Field | Value |
|-------|-------|
| Type | `duration` |
| Default | `10000` |
| Range | `1000` to `60000` |
| Unit | `ms` |
| Platforms | Google TV, tvOS |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

<a id="ui.video.fill.color"></a>

## `ui.video.fill.color`

The colour of the solid fill and the fallback of the ambient fill: a token reference such as {player.video.backdrop}, or a colour in #RRGGBB or #RRGGBBAA form. A theme must set it.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `"{player.video.backdrop}"` |
| Format | A token reference such as `{player.video.backdrop}`, or a colour in `#RRGGBB` or `#RRGGBBAA` form |
| Platforms | Linux, macOS, Windows, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `required` |
| Owned by the theme | yes |

<a id="ui.video.fill.filter"></a>

## `ui.video.fill.filter`

Name of a filter stack in the theme that the ambient fill applies to its copy of the picture. An empty value applies none; a name the theme does not define, or a stack that blurs by pixels, leaves the fill solid.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `""` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |

<a id="ui.video.fill.mode"></a>

## `ui.video.fill.mode`

What shows where the picture does not. A theme must set it. Solid stays the default on every platform until device evidence supports ambient.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"solid"` |
| Platforms | Linux, macOS, Windows, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `required` |
| Owned by the theme | yes |

| Value | Meaning |
|-------|---------|
| `solid` | Fill the area the picture does not cover with the fill colour. |
| `ambient` | Fill it with a filtered copy of the picture where frame sampling allows, and with the fill colour otherwise. |

<a id="ui.video.fit"></a>

## `ui.video.fit`

How the picture sits in the player box. Captions and controls are laid out in the box, so cover never pushes a caption out of view. A theme sets it with the manifest member fit. The SwiftUI renderer applies it on Apple platforms. Android applies it once its presenter lands.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"contain"` |
| Platforms | Linux, macOS, Windows, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | End user |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |

| Value | Meaning |
|-------|---------|
| `contain` | Show the whole picture inside the box and leave the rest to the fill. |
| `cover` | Fill the box with the picture and crop what falls outside it. |
| `stretch` | Distort the picture to the box. |
