# Accessibility

This guide lists what Lux does today for viewers who use captions, audio description, the keyboard, a remote or reduced
motion, and what your application has to add. The support differs by platform, and the guide says where a part is not
there yet. Nothing here replaces testing with the assistive technology that your viewers use.

## What is covered where

| Need | Web | Desktop | Apple and Android |
|---|---|---|---|
| Captions and subtitles with the viewer's style | Yes | Yes, with the macOS caption preferences | Adapters designed; the ports are not built yet |
| Audio description track | Yes | Yes | Same selection rules, ports not built yet |
| Keyboard and remote control | Yes | Yes | Not built yet |
| Screen reader | Native buttons, ranges, ARIA and live regions | Not yet: macOS exposes the controls to VoiceOver, untested by hand; Linux and Windows have no bridge | Not built yet |
| Reduced motion | `prefers-reduced-motion` and `ui.motion.reduce` | `ui.motion.reduce`, and the macOS Reduce motion setting | Not built yet |

The [compatibility matrix](../compatibility.md) is the authority for platform support.

## Captions

Lux shows captions from files, manifests and in-band CEA streams, and lets the viewer's own preferences decide the
look. The [text and captions guide](text-and-captions.md) covers tracks, `text.enabled`, `text.auto_select` and the
style settings. An app that has its own settings screen writes the viewer's choice with `Settings::SetUser`, so it
beats the platform preference and the author's style, and `Settings::ResetUser` hands the field back.

## Audio description

An audio description is an alternative audio track that narrates the picture. Lux recognises one from the HLS
`CHARACTERISTICS` attribute and from the DASH `Role` and `Accessibility` descriptors; the
[port contract](../architecture/port-contract.md) lists the exact values. Two things choose it:

- `tracks.audio.prefer_descriptions` asks for a description track when the stream has one, and the platform
  accessibility preference is combined with it.
- `SelectAudioTrack` switches to one at any time. An `AudioTrack` of kind `kDescriptions` marks it, so a menu can
  label it.

Both preferences apply at the next load. The [quality, tracks and buffering guide](quality-tracks-and-buffering.md)
shows how to list and select tracks.

## Keyboard and remote control

Every control is reachable from the keyboard, and the same key map drives the web element, the desktop window and
`lux-cli`:

| Key | Action |
|---|---|
| `Space` or `k` | Play or pause |
| `j` and `l` | Seek back or forward by two seek steps |
| Arrow keys | Move focus, and on the focused seek bar or volume slider seek by `ui.controls.seek_step_ms` (5000 by default) or change the volume by `ui.controls.volume_step` (0.05 by default) |
| `Enter` | Activate the focused control |
| `Escape` | Go back one level in the settings menu, or close it |
| `m` | Mute |
| `c` | Toggle the last shown caption track |
| `f` | Fullscreen |
| `Tab` and `Shift+Tab` | Move focus between the controls |

On the web, `ui.keyboard_shortcuts.enabled` (on by default) turns the single-key shortcuts off, which is the right
choice when the page has shortcuts of its own; Space and Enter still activate the focused control. Keys held with
Control, Alt or Meta stay with the browser. A control that has focus shows a visible focus ring.

For television remotes that deliver arrow and Enter keys, `ui.spatial_navigation` (`auto` by default) moves focus
between controls by direction, and the `tv` layout always does.

The theme decides how long the controls stay after the last input. A viewer who needs more time can have them stay on
screen: every official theme offers the `controls` option, and an app turns it on with `controls=always` in
`ui.theme.options`. They then never hide on their own, and a tap, Back or Escape still dismisses them.

## Screen readers

The `<lux-player>` element builds its controls from native buttons and range inputs. Each has an accessible name from
the shared string catalogue, and the seek bar and the volume slider report a readable value, such as a time, through
`aria-valuetext`. Menus use the `menu`, `menuitemradio` and `menuitemcheckbox` roles, and focus follows the
highlighted row. State changes are spoken once, in a polite live region for play, pause, seek and the start of an ad,
and in an assertive one for an error. A browser test runs axe-core over every state of the element on the mobile and
TV layouts; see the [web player element](../architecture/web-player-element.md#accessibility).

The desktop UI builds a platform-neutral accessibility tree for the same controls, with roles, names, values, stable
identifiers and the announcements. On macOS a bridge publishes it to NSAccessibility, so VoiceOver can find, read and
operate the controls, but nobody has checked that by hand yet. Linux and Windows have no bridge, so a desktop
application that needs screen-reader support today has to provide its own controls through the platform toolkit and
drive the player through the C++ API. The [desktop UI](../architecture/desktop-ui.md#accessibility) page tracks this.

## Reduced motion

`ui.motion.reduce` chooses whether the controls fade and slide or change state at once:

| Value | Behaviour |
|---|---|
| `platform` | Follow the system preference. This is the default |
| `always` | Reduce motion whatever the system says |
| `never` | Keep the motion whatever the system says |

The web element reads `prefers-reduced-motion`. The desktop player reads the macOS Reduce motion setting in
Accessibility > Display, at most once a second, so a change takes effect within a second. On Linux it reads no system
preference yet, so `platform` keeps the motion there and `always` is the way to reduce it. Reduced motion sets every
motion duration token to zero.

## Your part

Lux supplies the player. The page or the app around it still has to:

- name the content that is playing in the page around the player, and keep its headings and landmarks in order;
- offer captions and an audio description for the content it publishes, because a player can only show what the
  stream carries;
- keep contrast and size acceptable in any controls it adds, and take the design tokens from
  [`design-tokens.md`](../reference/design-tokens.md) when it restyles the player;
- avoid autoplay with sound, which the browser may block and a screen-reader user does not expect.
