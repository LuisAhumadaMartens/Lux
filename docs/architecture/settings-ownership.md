# Player settings and theme ownership

[ADR-0106](../adr/0106-keep-player-policy-in-settings-and-presentation-in-the-theme.md) defines the boundary.
The tables classify the settings and manifest fields in use at the time of the decision. Theme presentation
rows can still be writable settings in the current implementation. See the
[settings reference](../reference/settings/README.md) for the current keys and defaults, and the
[theme format](../reference/theme-format.md) for the current manifest schema.

## Player settings

| Area | Settings | What they control |
| ---- | -------- | ----------------- |
| Input | `ui.controls.seek_step_ms`, `ui.tv.seek_step_ms`, `ui.controls.volume_step`, `ui.seek_on_horizontal_scroll` (legacy), `ui.double_tap_seek.enabled`, `ui.double_tap_seek.devices`, `ui.keyboard_shortcuts.enabled`, `ui.spatial_navigation` | Available playback inputs and their effects |
| Full screen | `ui.fullscreen.mode`, `ui.fullscreen.lock_orientation`, `ui.fullscreen.swipe_gesture` | Presentation mode, device orientation and whether the gesture is available |
| System integration | `ui.pip.enabled`, `ui.pip.auto_enter`, `ui.pip.mirror_captions`, `ui.now_playing.enabled` | Integration with system surfaces and controls |
| Diagnostics | `ui.statistics.enabled` | Whether viewers can open playback statistics |
| Accessibility and direction | `ui.motion.reduce`, `ui.controls.rtl_layout` | Motion preference plus layout direction and input mapping in right-to-left locales. A separate decision covers future ownership of the direction setting |
| Theme selection | `ui.theme.id`, `ui.theme.options` | Which theme to use and what choices the app requests from that theme |
| Theme trust | `ui.theme.signature`, `ui.theme.publishers`, `ui.theme.trust.update_url`, `ui.theme.trust.max_age_days` | Load policy |
| Captions and track preferences | `text.*`, `tracks.audio.preferred_languages`, `tracks.audio.prefer_descriptions` | Control track selection, caption rendering, and parsing. Caption styles have their own selection and precedence under [ADR-0093](../adr/0093-attach-caption-styles-apart-from-themes-and-resolve-them-beneath-author-styling.md) |
| Output | `playback.video.surface_type`, `playback.video.tunneling`, `playback.display.rate_match`, `playback.display.match_dynamic_range`, `render.video.scaling_filter`, `video.hdr.mode`, `video.tone_mapping.algorithm` | Select and configure engine and platform output |
| Event delivery | `player.events.timeupdate_interval_ms` | Set the app-facing event interval |
| Ad input | `ads.ui.keyboard_shortcuts_during_ads` | Set which actions the app allows during an ad |

## Theme presentation

| Area | Existing settings | What the theme supplies |
| ---- | ----------------- | ----------------------- |
| Layout | `ui.layout.desktop`, `ui.layout.mobile`, `ui.layout.tv`, `ui.controls.order`, `ui.controls.hidden` | Layouts, control placement, order, and visibility. Player policy and the capabilities of the current mode determine which controls are available |
| Idle and busy states | `ui.controls.auto_hide_ms`, `ui.controls.idle`, `ui.spinner.delay_ms` | How and when shared UI states appear |
| Seek bar | `ui.progress.rest`, `ui.progress.wake`, `ui.progress.proximity_px`, `ui.progress.knob`, `ui.progress.segments`, `ui.progress.preview` | Rest and awake presentation, the knob, segment marks, and seek preview |
| Scroll routing | `ui.scroll_on_line` | Whether line scrolling seeks, changes volume, does both, or remains with the page |
| Clock | Manifest `clock`. Older themes can supply `ui.time.mode` and `ui.time.toggle` | Initial format and cycle on activation. The layout places the time labels |
| Surfaces | `ui.surface.glass.enabled` | Control surface treatment, with a solid fallback on renderers without glass |
| Picture | `ui.video.fit`, `ui.video.fill.mode`, `ui.video.fill.color`, `ui.video.fill.filter` | Fit within the box and the surrounding fill |
| Preferred box | `ui.size.mode`, `ui.size.aspect_ratio`, `ui.size.dynamic.min_aspect_ratio`, `ui.size.dynamic.max_aspect_ratio`, `ui.size.dynamic.follow_ads` | Preferred dimensions when the host leaves a dimension free. Host constraints and presentation modes still apply |
| Ad labels | `ads.ui.show_countdown`, `ads.ui.show_pod_position` | Presentation of remaining ad time and position within the ad pod, subject to provider and ad-band rules |
| Live | No appearance key in contract 1 | How the player draws the `LIVE` label and the available rewind window |

Theme presentation consumes facts that the player reports for a particular instance, such as the current playback
position, duration, seekable range, live edge, buffering, and control visibility. For example, the player can report
a live edge and a delay behind it, and the theme can choose which labels to show for those values.

## What the registry enforces

The [settings reference](../reference/settings/ui.md) marks a key as owned by the theme once its migration is done.
While a theme is attached, an app value for such a key is stored and not applied. These keys are owned by the theme:

- the seek bar: every `ui.progress.*` key;
- the bottom shade: every `ui.surface.bottom_shade.*` key;
- the control appearance: `ui.controls.centre_play`, `ui.controls.glass`, `ui.controls.shadows`,
  `ui.controls.skip_feedback`, `ui.controls.volume_direction` and every `ui.controls.spacing.*` key;
- `ui.controls.idle`, `ui.spinner.delay_ms` and `ui.spinner.size_px`;
- the hide delays: `ui.controls.auto_hide_ms`, `ui.controls.auto_hide_touch_ms` and `ui.controls.auto_hide_tv_ms`;
- the fill: `ui.video.fill.mode` and `ui.video.fill.color`;
- the clock: `ui.time.mode`, `ui.time.toggle` and `ui.time.separator`.

The other presentation keys in the table above still accept an app value over the theme. `ui.surface.glass.enabled`
is also how an app turns off a costly effect. An app fits the picture, sizes the box and hides or orders controls with
their own settings.

Two options of every official theme cover what an app could set before. `controls=always` stops the controls hiding
on their own, and `fill=ambient` fills around the picture with the picture itself. An app sets either in
`ui.theme.options`. A theme from someone else offers them only if it declares them.

## Manifest fields and declared options

| Group | Manifest fields | Role |
| ----- | --------------- | ---- |
| Theme metadata | `$schema`, `format`, `requires`, `id`, `version`, `name`, `description`, `authors`, `licence`, `preview` | Identify the theme, describe its contents and select the contract used to validate it |
| Theme presentation | `schemes`, `tokens`, `layouts`, `layoutDefaults`, `icons`, `routeControls`, `decorations`, `fonts`, `surfaces`, `animations`, `filters`, `fit`, `sizing`, `aspectRatio`, `settings` | Supply the assets and default choices for playback presentation. `fit`, `sizing` and `aspectRatio` name three theme values |
| Theme-declared options | `options`, with `values`, `default`, `description`, `tokens` and `settings` in each declaration | Publish the choices a host can offer and the presentation each choice applies |

The manifest's `settings` member and option overlays use the allow-list in the
[theme contract](../../design/contract/README.md). The contract lists which of the legacy keys a manifest can use. The [theme authoring guide](../guides/designing-a-theme.md#offer-options) shows
how to declare an option with the current contract.
