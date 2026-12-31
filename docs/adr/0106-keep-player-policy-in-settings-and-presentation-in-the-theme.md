# 0106 — Keep player policy in settings and presentation in the theme

- **Status:** Accepted on merge
- **Date:** 2026-12-30
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #2262

## Context

[ADR-0069](0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md) lets themes supply defaults in
the settings registry. An app can override individual parts of a look by setting keys such as `ui.time.mode`.
Those overrides can carry over to a theme that puts the clock in a different place or uses a different display.
The maintainer assigned ownership of those choices to the theme in
[#2262](https://github.com/LuisAhumadaMartens/Lux/issues/2262).

## Decision drivers

- Each theme supplies a complete look with consistent settings for its layouts, surfaces and controls.
- An app retains control of playback, input, accessibility, the host container and the facilities it enables.
- Themes use the same playback facts and shared UI implementation on every renderer.

## Considered options

1. Keep visual choices in the layered registry and let any app override them globally.
2. Move visual choices to the theme and let apps select variations that the theme declares.

## Decision

Use option 2. The three groups and their current keys and fields are listed in the
[settings ownership inventory](../architecture/settings-ownership.md).

- **Player settings** carry engine and app policy. The player exposes facts such as position, duration when
  known, the seekable window, the live edge, stalls, ad state and whether controls are idle.
- **Theme presentation** determines what to draw from those facts. It includes which time labels appear and
  where, the time format and the sequence of formats the clock cycles through. Remaining time is derived from
  the playback facts using the theme's display policy. The shared UI and renderers implement the supported
  primitives. A theme declares their parameters as data. The same rule covers idle states, hide timing,
  progress styling, fill and the appearance of the LIVE badge.
- **Theme options** let an app select among presentations offered by the active theme. Use the existing
  `options` manifest member and `ui.theme.options` setting. A declaration defines a finite set of named
  values, including a default. A switch can declare `off` and `on`. Each value can select token files and
  theme presentation data. A declaration belongs to its theme, so an app should use the active theme's
  declarations when building an options UI.

For `ui.theme.options`, retain the validation and reporting in
[ADR-0069](0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md) and
[ADR-0080](0080-register-run-time-themes-with-the-player-and-follow-the-theme-settings-live.md).
Entries take the form `name=value`. Omission uses the declaration's default. The resolver rejects malformed
entries, duplicate selections for a declared name and values outside that declaration. It keeps a well-formed
entry for an undeclared name without applying it. The theme applies selected overlays in ascending ASCII order
of the option name. A failed resolution leaves the previously resolved theme active and reports the diagnostics.

The `ui.controls.rtl_layout` setting continues to govern timeline and control direction in RTL locales. The
setting affects navigation and the relationship between pointer coordinates and time. Its ownership is reserved
for a separate decision.

## Consequences

This decision supersedes ADR-0069's global override rule for presentation as each field moves. The current
contract and settings registry continue to serve existing bundles during the migration. Each migration must
define how the shared resolver reads the old representation and verify that the bundled themes retain their
intended defaults.

Move the clock first. Resolve the initial mode and cycle sequence in theme data, use the shared clock state
and layouts, and give each bundled theme its current defaults. Test a theme switch with another mode selected,
a clock without a cycle sequence and an older bundle. The settings reference and SDK examples should direct
apps to the active theme's options once each former override is retired.

Migrate the remaining visual groups with the corresponding shared format and renderer work. Host feature
availability, ad policy, caption preferences and reduced-motion preferences continue to constrain the
presentation. [ADR-0070](0070-size-the-player-from-a-preferred-aspect-ratio-and-fill-the-frame-through-bounded-filter-stacks.md)
governs host sizing, and
[ADR-0093](0093-attach-caption-styles-apart-from-themes-and-resolve-them-beneath-author-styling.md)
governs caption styling.

## Amendment: hide delays and fill, 2026-12-30

Apps used the hide delays to keep the controls on screen, and the fill mode to turn on ambient fill. The maintainer
decided on [#2262](https://github.com/LuisAhumadaMartens/Lux/issues/2262) that an app keeps both abilities and that,
without them, every theme looks exactly as designed.

- Every official theme declares `controls` with the values `theme` and `always`, and `fill` with the values `theme` and
  `ambient`. `theme` is the default and brings no settings.
- A hide delay of 0 in `ui.controls.auto_hide_ms` stops the controls hiding on their own. `controls=always` sets this
  delay and the touch and television delays to 0.
- A viewer can still dismiss controls that stay, with a tap, Back or Escape, and the next input brings them back. Back
  therefore still leaves a television player: the first press hides the controls and the next reaches the app.
- The three hide delays, `ui.video.fill.mode` and `ui.video.fill.color` belong to the theme. An app value does not
  apply while a theme is attached.
- Picture fit, the preferred box and hiding or ordering controls stay player settings.
