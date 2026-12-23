# Settings: ui

> **Generated file. Do not edit.** This page is generated from `settings/schema/*.toml` by `tools/settings/generate.py`. Change the schema and run `python3 tools/settings/generate.py`; hand edits are overwritten and fail the drift check.

33 settings in the `ui` namespace. See the [settings reference index](README.md).

<a id="ui.controls.auto_hide_ms"></a>

## `ui.controls.auto_hide_ms`

Inactivity before the controls hide. The default of 3000 ms follows #97.

| Field | Value |
|-------|-------|
| Type | `duration` |
| Default | `3000` |
| Range | `1` to `9223372036854775807` |
| Unit | `ms` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `optional` |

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

<a id="ui.fullscreen.lock_orientation"></a>

## `ui.fullscreen.lock_orientation`

Orientation lock requested in fullscreen on phones, following the maintainer decision recorded for #1811. A phone is a device whose primary pointer is coarse and whose shorter screen side is under 600 CSS pixels. Tablets, desktops and televisions are never locked. Where the platform has no lock or refuses it, the orientation is left alone.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"landscape"` |
| Platforms | Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
| Themeable | `no` |

| Value | Meaning |
|-------|---------|
| `none` | Leave orientation unchanged. |
| `landscape` | Lock landscape in fullscreen on phones, whatever the video shape. |
| `content` | Lock landscape for a landscape or square video and portrait for a portrait video, on phones. |

<a id="ui.fullscreen.mode"></a>

## `ui.fullscreen.mode`

Fullscreen presentation preference. Auto selects pseudo-fullscreen on iPhone and element fullscreen where supported. Native video fullscreen is not permitted during an ad break.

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

Lets a vertical swipe on the video enter fullscreen (swipe up) or leave it (swipe down) on touch screens. Off by default because it takes vertical panning away from the player surface while inline, so a page can no longer scroll by dragging on the video.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | Web |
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
| Themeable | `no` |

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
