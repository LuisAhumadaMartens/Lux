# Default icons for Lux themes

Extend the original Lux artwork in the [shared icon contract](../architecture/shared-icons.md) on a 24-unit grid.
Use Lucide's stroke discipline and Tabler's transport coverage as references. Draw and review each animated
family together so its paths correspond. This keeps the fallback small, gives themes one name per glyph
and lets artwork match Lux's controls without carrying a whole catalogue. The [theme format draft in PR #1684](https://github.com/LuisAhumadaMartens/lux/pull/1684)
puts the embedded fallback under `design/icons` and theme overrides in one SVG per icon.

## Prototype provenance

The supplied prototype embeds the centre play triangle, small play and pause, volume and mute, diagonal
full-screen arrows and overflow dots as SVG. The small pair uses an 18-unit view box, and the volume, full-screen
and overflow controls use a 22-unit box. The playback overlay renders captions as text. The prototype
contains no separate captions-control glyph. Its external style sheet is for typography, and the SVG markup
contains no source or licence credit.

The review compared the prototype's shape elements with relevant upstream exports at the revisions
below. The comparison tokenised path commands and coordinates, ignoring whitespace, commas, and number
formatting, and compared primitive geometry such as rectangle dimensions and circle radii. It found no exact
matches. The play triangle, pause bars, and opposing arrows resemble common media-control shapes. The results
leave authorship uncertain and allow for an edited or rescaled source. Treat the prototype SVGs as unlicensed
and keep them as visual references pending evidence of provenance and licence.

## Catalogue comparison

The byte counts cover four upstream static files for play, pause, and entering and exiting full screen.
The compressed figure measures their concatenated source bytes in one gzip stream. Per-file package sizes
differ. The small spread in compressed size makes coverage and animation geometry the deciding factors.

| Source and sampled style | Coverage and consistency | Four SVGs raw / gzip |
| --- | --- | ---: |
| [Material Symbols][material] · rounded 24 px · Apache-2.0 | Broad media coverage including timed skips, captions, quality, speed, and PiP. The variable font exposes fill, weight, grade, and optical size. Static SVGs use a 960-unit view box. Variable fill interpolates the style of a single glyph. | 2,045 B / 577 B |
| [Lucide][lucide] · 24-unit outline · ISC with [listed Feather artwork under MIT][lucide-licence] | Round 2-unit strokes, distinct skip and scan controls, captions on and off, and PiP. The zero-, one-, and two-wave icons share the speaker body. Animate the waves independently. The rounded play path and two pause rectangles need adaptation for a morph. | 1,351 B / 339 B |
| [Phosphor][phosphor] · regular · MIT | Six discrete weights with 256-unit exports. Includes skip, scan, captions, and PiP, plus four speaker glyphs for none, low, high, and mute. A fourth volume level and the app-specific live and ad states would need drawing. | 1,371 B / 467 B |
| [Tabler][tabler] · 24-unit outline · MIT | Consistent 2-unit outline with separate filled variants for many glyphs. Includes timed skips, previous and next, subtitles and subtitles off, and PiP. The sampled maximise and minimise pair uses four open corner paths with corresponding commands and is a practical morph reference. | 1,963 B / 531 B |
| [Heroicons][heroicons] · 24-unit outline · MIT | Coherent 24-unit outline and solid families at 24, 20, and 16 units. Basic transport, speaker, and full-screen arrows. Dedicated caption, PiP, and stepped volume glyphs are missing from the sampled family. | 1,315 B / 383 B |

The pinned files for the size sample are `play_arrow`, `pause`, `fullscreen` and `fullscreen_exit`
(their rounded `*_24px.svg` exports), `play`, `pause`, `maximize` and `minimize` for Lucide,
`play`, `pause`, `corners-out` and `corners-in` for Phosphor, `player-play`, `player-pause`,
`maximize` and `minimize` for Tabler, and `play`, `pause`, `arrows-pointing-out` and
`arrows-pointing-in` for Heroicons. Each sampled play and pause pair needs work to satisfy the draft theme
packer's matching topology rules. Even matching commands need a check of part IDs, point order, and intermediate
frames. Check semantically specific controls, such as go to live and an ad break marker, in a player context.

[ADR-0014](../adr/0014-dependency-and-licensing-policy.md) allows Apache-2.0, MIT, and ISC subject to their notice
requirements. If any upstream path is later copied or adapted, record the source revision and retain the
applicable terms and notices. Exclude Remix Icon under its current custom licence. Its January 2026 terms permit
ordinary app integration and restrict standalone redistribution and competing icon products, which matters for
reusable theme assets. [Remix Icon licence](https://github.com/Remix-Design/RemixIcon/blob/master/License)

## Drawing guide

- Use a `viewBox` of `0 0 24 24` with a nominal 20-unit live area. Start outlines at 2 units, with round
  caps, round joins and a 2-unit gutter between separate details. Use a 2-unit outer corner radius for rounded
  frames and adjust small interior corners to preserve gaps. Centre asymmetric silhouettes by eye. [Lucide icon specification](https://lucide.dev/contribute/icons/specification)
- Use filled silhouettes for primary transport and outlined shapes for secondary controls. Draw filled
  variants to the same optical bounds. Keep each theme's chosen variant as the file for that icon ID.
  Indicate states with geometry as well as colour, such as a slash for mute and a distinct caption-off detail.
- Review the artwork at 16, 20 and 24 logical pixels and at the larger centre-play size used by the design.
  Simplify gaps and internal details at the smallest size. Keep the SVG geometry independent of the hit target
  and give the control its accessible name through the UI.
- Use the draft theme's bounded SVG subset, `currentColor` and declared colour tokens. For a path morph, give
  corresponding parts stable IDs. After normalisation they need the same subpath counts, closure and segment
  counts. Align winding and point order, then check the intermediate frames for folding or disappearances.
  Use an opacity transition when two silhouettes need different topology.
- The shared fallback generator accepts only closed polygons with absolute `M` and `L` commands. Convert
  stroked or curved artwork to closed polygons before adding it to that generator, or use the theme asset
  pipeline for SVGs that need strokes or curves.

## Canonical catalogue

The IDs below are the proposed theme contract names. Preserve existing IDs and aliases from the shared icon
contract. Volume numbers describe displayed levels and keep their existing token names where available.

| Group | Icon IDs | Motion |
| --- | --- | --- |
| Transport | `play`, `pause`, `replay`, `seek_back`, `seek_forward`, `previous`, `next` | **Play ↔ pause**. Draw corresponding closed parts for the rounded triangle and pause bars, and check the join mid-transition. Seek steps and previous or next items use distinct glyphs. |
| Volume | `volume_zero` (0), `volume_low` (1), `volume_medium` (2), `volume_on` (3), `volume_off` (mute) | **0 ↔ 1 ↔ 2 ↔ 3** and transitions to or from mute. Keep a fixed speaker part. Fade named waves and the mute slash independently, or use matching paths for wave geometry. |
| Tracks | `captions` (on), `captions_off`, `audio_track`, `chapters` | **Captions on ↔ off**. Keep the frame stable and animate the state detail. |
| Options | `settings`, `quality`, `speed`, `lock`, `more`, `close` | Static glyphs. |
| Display | `pip`, `fullscreen_enter`, `fullscreen_exit` | **Enter ↔ exit full screen**. Keep the same named parts for each corner and consistent point order. |
| Playback status | `spinner` (loading), `live`, `go_to_live`, `ad_marker`, `error` | Loading can loop through the draft `loading` or `buffering` slot. Use separate glyphs for live status, the go-to-live action and the ad marker. |
| Platform routes | `airplay`, `cast` | Reserved identifiers. The platform or SDK owns the glyph and its state progression. |

The draft's `playPause`, `captionsToggle` and `fullscreenToggle` slots cover the named pairs. The draft
describes three displayed volume states. The table reserves assets for all requested levels and mute.
If Lux displays more states, update the volume slot's state description with that UI change. The existing
`seek`, `skip_ad`, `dot` and `open_external` IDs remain available. A timeline ad marker serves a different
purpose from the skip-ad action.

### Platform route controls

- **AirPlay on Apple platforms.** Use `AVRoutePickerView` so the system supplies the audio or video glyph.
  Themes may set its size, `tintColor` and `activeTintColor`. Apple's identity guidance restricts the use of
  the AirPlay icon and name in custom interactive elements.
  [Apple AirPlay guidance](https://developer.apple.com/design/human-interface-guidelines/airplay)
  [AVRoutePickerView](https://developer.apple.com/documentation/avkit/avroutepickerview)
- **AirPlay in Safari.** Follow Apple's custom media-control example for the web picker. Use the official
  video glyph from Apple Design Resources in black, white, or one custom tint. Show the control when
  `webkitplaybacktargetavailabilitychanged` reports an available target. Activate it with
  `webkitShowPlaybackTargetPicker()`. Lux applies the custom media-player guidance to this picker button
  and the identity restriction to other interactive elements.
  [Safari media controls](https://developer.apple.com/documentation/webkitjs/adding_an_airplay_button_to_your_safari_media_controls)
  [Apple Design Resources](https://developer.apple.com/design/resources/)
- **Cast.** Use the SDK's `google-cast-launcher` on the web, `MediaRouteButton` on Android and Google TV,
  and `GCKUICastButton` on iOS. The SDK provides the glyph and dialog for connecting, controlling, and
  disconnecting. Follow the checklist for placement and for disconnected, connecting, and connected states.
  [Cast button checklist](https://developers.google.com/cast/docs/design_checklist/cast-button)
  [Cast dialog checklist](https://developers.google.com/cast/docs/design_checklist/cast-dialog)
- **PiP and full screen.** The table covers Lux-owned controls. System-owned controls retain their platform
  presentation, and AVKit provides images for native PiP controls.
  [Apple PiP guidance](https://developer.apple.com/documentation/avkit/adopting-picture-in-picture-in-a-custom-player)

Place both route controls at the top level of the control bar. The theme contract reserves `airplay` and `cast`
for host controls and allows only the tint and size that the platform supports. Keep their geometry outside
the theme's override and animation maps.

## Draft layout

Keep the fallback assets in `design/icons` with the contract. An official theme can provide overrides under
`themes/<name>/icons/`. A community theme uses the same relative layout inside its own bundle. Use lower-case
snake case for the manifest keys and lower-case kebab case for the SVG files, as in the draft examples:

```json
{
  "icons": {
    "play": "icons/play.svg",
    "pause": "icons/pause.svg",
    "volume_low": "icons/volume-low.svg",
    "fullscreen_exit": "icons/fullscreen-exit.svg"
  }
}
```

When a community theme omits a glyph with embedded artwork, the draft calls for a validation warning and
uses the embedded glyph. Proposed IDs such as `volume_zero` and `volume_medium` need embedded artwork before
they can fall back. Official themes provide all themeable glyphs. The draft JSON Schema validates key and
path syntax and excludes `airplay` and `cast` from SVG overrides. Its `routeControls` object accepts token
references for tint, active tint, and size. The theme contract validator would enforce the full inventory
of themeable IDs.

[material]: https://github.com/google/material-design-icons/tree/10ecc14790612ca8fd164e3f4ffe9c16fc50d5b7/symbols/web
[lucide]: https://github.com/lucide-icons/lucide/tree/800d7ece06c5849706e449a2de95437cdc769bf8/icons
[lucide-licence]: https://github.com/lucide-icons/lucide/blob/800d7ece06c5849706e449a2de95437cdc769bf8/LICENSE
[phosphor]: https://github.com/phosphor-icons/core/tree/2b75f3ad12b420c9504ef05df8d2564a28f8500e/assets/regular
[tabler]: https://github.com/tabler/tabler-icons/tree/73028c746ef786aa6ee7382a13452cb45c020196/icons/outline
[heroicons]: https://github.com/tailwindlabs/heroicons/tree/616b7a4dbbf3d011760af8066262cd5c6b3868f3/optimized/24/outline
