# 0069 — Load every look from a theme folder through one resolver in Umbra

- **Status:** Accepted
- **Date:** 2026-12-20
- **Amended:** 2026-12-23, compiled themes are the default (#1946)
- **Amended:** 2026-12-30, a theme sets the look of the statistics panel (#1686)
- **Amended:** 2026-12-31, themes can select scroll routing
- **Amended:** 2026-12-31, the first three themes are removed and Dawn is the default (#2883)
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #1660

## Context

[ADR-0007](0007-ui-architecture.md) splits the interface into tokens for appearance, the headless `umbra::ui` for
behaviour and a thin renderer per platform. [ADR-0019](0019-design-tokens.md) generates the tokens from DTCG
sources into CSS, TypeScript, Swift, Kotlin and C++, and sketches runtime themes as a token map that each SDK
loads with its platform's JSON support. Four things have changed since.

- **The look is more than tokens.** The maintainer's prototype varies the layout (one inline row, two rows, a
  scrubber flush with the bottom edge, hybrids), the track and its surfaces (an invisible resting line, proximity
  wake, a buffer bar, a glass dock, chapter segments), the time display and several behaviour parameters. Today
  each renderer hard-codes one arrangement: `ComputeLayout` on desktop, a style sheet on the web.
- **The maintainer ruled out a built-in look** (#1660, 2026-12-20). Player code contains no look. Every look,
  including the default, comes from a theme in one on-disk format, a folder or a bundle. Releases bundle every
  official theme. If any part is compiled, the build takes one or more theme folders as input and fails without
  one, and a theme behaves identically whether it was compiled in or loaded at run time. Themed controls stay in
  full screen on iOS, iPadOS and tvOS. The website will later switch the demo player between themes live.
- **Colours are authored in OKLCH** (#1660). This ADR defines the colour pipeline for theme files.
- **The maintainer decided what a theme may carry and how it is trusted** (five rounds on #1684, 2026-12-21). A
  theme ships its own icons and may ship fonts and vector animations, all as data. Contrast is checked at the
  WCAG 2.2 level AA minimums and no more strictly. A theme has a stable identifier and a version, and from
  Lux 1.0 a bundle can be signed without Lux holding a key. Official themes live in this repository under
  `themes/`, and community themes live outside it.

Three earlier questions are still open and are answered here: the runtime theme document of ADR-0019, which
the playground export (#159) and the
[implementation contract](../architecture/adr-0017-0019-implementation-contract.md) left unreviewed; the JSON library that ADR-0019 says a C++ theme loader waits for; and the word *theme*, which
ADR-0019 uses for the dark and light modifier.

The research, the prior art and the measurements are in
[Theming, video sizing and filters](../research/theming-sizing-and-filters.md).
[ADR-0070](0070-size-the-player-from-a-preferred-aspect-ratio-and-fill-the-frame-through-bounded-filter-stacks.md)
decides sizing, fit, fill and filters, which a theme refers to.

## Decision drivers

- No look in player code, and one format for every look.
- A theme compiled into a build and the same theme loaded at run time must be indistinguishable.
- A theme from an unknown author must be safe to load: it cannot run code, reach the network, break focus or
  accessibility, or exhaust memory. Validation gives that safety, with or without a signature.
- An author designs everything a person sees: icons, type and motion. Lux ships primitives and no prepackaged
  effect.
- A person choosing a theme can see who published it, and an old version cannot be passed off as the current one.
  Lux holds no long-lived signing key that could leak.
- Behaviour stays in `umbra::ui` ([ADR-0028](0028-headless-ui-state-machine.md)), so D-pad navigation, focus and
  accessibility do not depend on a theme.
- Every option is reachable through the settings system ([ADR-0017](0017-settings-schema-and-configuration.md)),
  with one precedence order.
- No new dependency where an internal implementation is reasonable
  ([ADR-0059](0059-justify-each-dependency-against-an-internal-implementation.md)).
- Switching themes while playing must not disturb playback, so the website can offer a live switcher.

## Considered options

Where a theme is read, validated and resolved:

1. **A — In each SDK**, with the platform's JSON support, as ADR-0019 sketched.
2. **B — At build time only.** A generator turns theme folders into code for each renderer.
3. **C — Once, in Umbra.** One module validates and resolves a theme on every platform, and a build embeds the
   validated folder instead of generated code.

How a theme describes layout:

1. **L1 — A fixed list of named layouts** built into the player, chosen by a theme.
2. **L2 — Rows of items from a fixed vocabulary**, defined by the theme and validated.
3. **L3 — Markup or platform views** supplied by the theme.

How a theme's publisher is established:

1. **S1 — A digest only.** No signature; the app's transport is the only evidence of origin.
2. **S2 — Keys that Lux and each author hold.** A hybrid Ed25519 and ML-DSA signature, with Lux's private keys
   offline or in a hardware module and a registry of author keys.
3. **S3 — Sigstore keyless signing.** A short-lived certificate names the workflow or person that signed, and
   a public transparency log records every signature.

## Decision

Chosen options: **C, L2 and S3.** A theme is a folder in one format. A new Umbra module, `umbra::theme`, is the
only code that validates and resolves it. A build embeds validated folders; an app registers more at run time;
both take the same path through the resolver. A theme arranges a fixed vocabulary of items into rows, sets
themeable settings, and carries its own icons, and optionally fonts and animations, as data. Nothing in it is
executable. From Lux 1.0 a bundle may carry a Sigstore signature, which tells a person who published a theme and
never decides whether the theme is safe.

### Vocabulary

- A **theme** is a complete look: a folder in the format below.
- ADR-0019's `theme` modifier, with the contexts `dark` and `light`, is renamed **`scheme`**. A theme provides
  one or both schemes. The old modifier name stays as an alias for one minor release, the grace period ADR-0019
  gives a renamed token.
- The **theme contract** is everything a theme may refer to: token names and types, icon names, control
  identifiers, layout items, animation slots and their targets, filter operations and themeable settings. It has
  one integer version.
- A **diagnostic** is what validation reports: an error, which rejects the theme, or a warning, which does not.
  Each names its rule and the manifest member, file or token pair it is about.

### The theme folder

```text
<name>/
  theme.json              manifest: identity, options, layouts, surfaces, filters, fonts, animations, settings
  tokens/
    base.tokens.json      DTCG 2025.10 tokens: a value for every semantic token
    <modifier>-<context>.tokens.json
  icons/<icon-name>.svg   one file for each icon the theme draws
  decorations/<name>.svg  optional
  fonts/<file>            optional font files, each with its licence text
  preview.svg             what a theme switcher shows
  LICENCE
```

- `theme.json` follows the [theme schema](../../design/contract/theme.schema.json). It names the theme
  (`id` in reverse-DNS form, `name`, `version`), the contract version it was written for, its schemes, its token
  files for the base and for each context of `scheme`, `contrast`, `density`, `motion` and `dynamic-range`, its
  icons, and the sections described below.
- `id` never changes for the life of a theme, and `version` is a Semantic Versioning 2.0.0 version without build
  metadata. Together they name one release of a theme.
- Token files stay pure DTCG, so DTCG tools read them. Colours are DTCG colour values and are authored in
  OKLCH: `{"colorSpace": "oklch", "components": [0.662, 0.187, 249.8]}` is the blue the maintainer chose for the
  original two-row look. sRGB and Display P3 are accepted as inputs. A theme may define private primitives; it
  must give every semantic token a value and may override component tokens.
- The contract, not a theme, owns token names, types, descriptions, stability levels, the ranges of dimension
  tokens such as `target.minimum` for each density, the contrast pairs of #58 with their roles, the default
  aliases from component tokens to semantic tokens and the default icon set. `design/` becomes that contract,
  and its values move into the official theme folders under `themes/`.
- A theme folder contains no script, no markup, no shader, no raster image and no address. Paths in the
  manifest are relative, lower-case and cannot leave the folder.
- A **bundle** is the same folder as one JSON document in the canonical form of RFC 8785, which fixes the order
  of keys and the spelling of numbers and strings: every file under its relative path, with font files as
  base64. It is what an app downloads and what a build embeds, its file extension is `.lux`, and its SHA-256
  digest identifies the theme's exact content.
- **`.lux` stands for Lux User eXperience.** A theme bundle carries the whole look and feel of the player:
  tokens, layouts, icons, fonts and animations, so the extension names the user experience rather than only a
  theme. Other kinds of Lux file may use `.lux` later, so the identifiers of the type stay specific to themes;
  the Apple uniform type identifier is `cat.lux.theme`.

### Where themes live

- **Official themes live in this repository** under `themes/<name>/`. A fresh clone builds with them, a change
  to the contract and the matching change to every official theme land in one pull request, and the existing
  design check validates every official theme whenever `design/`, `themes/` or `umbra/theme/` changes. There are
  no git submodules. `themes/index.json` lists the official themes in order, and the first entry is the default
  look, which the maintainer chooses.
- **Each release attaches every official theme as its own bundle**, `<id>-<version>.lux`, so one theme can
  be downloaded without the project. From Lux 1.0 these files are the signed artefacts.
- **Community themes stay outside this repository.** A GitHub template repository, `lux-theme-template`, holds a
  working theme folder, the workflow that validates, packs and signs it, and a link to the guides. It is the
  target of the website's "Design your own theme" button. A gallery comes later, as an index repository or the
  website's theme panel. It lists themes by link, digest and signing identity and never copies them.
- An official theme moves to its own repository only if it grows large or gains its own maintainer. The format
  is the same in either place.

### Layout

A theme defines named layouts. Each layout says which layout classes of ADR-0028 it serves (`desktop`, `mobile`,
`tv`) and contains:

- **slots**: ordered lists of built-in control identifiers for `leading`, `centre`, `trailing`, `top_leading` and
  `top_trailing`, and a `rest` slot that receives custom controls and any placeable built-in control the layout
  does not list, so a control added in a later release always has a place. Three built-in controls are not
  placeable: `seek_bar` is the `progress` item, and `skip_ad` and `ad_learn_more` belong to the ad band;
- **regions**: `top`, `centre`, `bottom` and `edge`, the last flush with the bottom of the player. A region has an
  optional surface and up to three rows. A row is a list of items: `progress`, `time_primary`, `time_secondary`,
  `title`, `spacer` or a slot. At most one item in a row grows.

The prototype's layouts are all rows of these items: the inline row is `leading, time_primary, progress,
time_secondary, trailing`; two rows put `progress` alone above the buttons; the edge-flush layout puts `progress`
in `edge`; a hybrid uses `centre` and `top` as well. The
[example manifests](../../design/contract/README.md) show each one.

Rows with one growing item map directly onto a flex row on the web, a horizontal stack in SwiftUI, a `Row` in
Compose and the desktop renderer's existing row packing, so no renderer needs a constraint solver.

`umbra::ui` consumes the layout, not only the renderers. It publishes the regions, rows and items in the
ViewModel and derives the focus graph from row order and item order, so a renderer never reports geometry for
focus and a theme cannot produce an unreachable control. That holds only while the renderer draws what the engine
ordered, so a renderer attached over the C ABI declares that it draws layouts, and until it does the controls and their
focus keep the built-in slot arrangement while the rest of the theme applies. The ad band of
[ADR-0042](0042-keep-player-chrome-off-the-ad-and-reduce-it-to-an-ad-band.md) is not a layout: a theme styles it
through tokens, and its structure and geometry stay fixed.

The manifest's `layoutDefaults` maps every class served by any layout to exactly one layout name. Validation
rejects a missing or extra class, an unknown name or a layout whose `classes` omit that class. Official themes
serve all three classes. An empty effective `ui.layout.<class>` selects that class's named default. A non-empty
value must name a layout serving the active class. An unsupported class or invalid override fails selection.
For example, Harbour serves mobile with both `edge` and `hybrid` and defaults to `hybrid` in either key order.

The desktop and web renderers apply shared [narrow-player defaults](../architecture/theme-bundle.md#narrow-players)
after selecting a layout. The defaults use the player's own width and preserve settings focus when that width changes.
Controls moved into settings retain the integrator's visibility choices.

### Themes are a settings layer

Everything a theme chooses, as opposed to defines, is a setting. ADR-0017's precedence gains one layer:

1. compiled default;
2. port default;
3. **theme**;
4. integrator configuration;
5. user preference;
6. per-source override.

- The settings schema gains a `themeable` field with the values `no` (the default), `optional` and `required`.
  A theme's `settings` section may set only themeable keys; any other key fails validation. This is the allow
  list the issue asks for: a theme cannot touch networking, DRM, ads or anything else outside `ui.`.
- A key marked `required` is part of the look, so every theme must set it and its compiled default is never
  drawn. Track style, time display and fill are `required`. The `ui.layout.*` keys and timing parameters such
  as `ui.controls.auto_hide_ms` are `optional`.
- Integrator and user layers override a theme key by key, and integrator locks work unchanged. A user's caption
  preferences therefore always outrank a theme's caption tokens.
- Proposed keys, all `experimental` until the redesign: `ui.theme.id`, `ui.theme.options`, `ui.layout.desktop`,
  `ui.layout.mobile`, `ui.layout.tv`, `ui.progress.rest` (`hidden`, `line`, `buffered`), `ui.progress.wake`
  (`always`, `hover`, `proximity`), `ui.progress.proximity_px`, `ui.progress.knob` (`always`, `awake`, `never`),
  `ui.progress.segments` (`none`, `chapters`), `ui.progress.preview` (`none`, `time`, `thumbnail`),
  `ui.time.mode` (`elapsed_total`, `elapsed_remaining`, `split_total`, `split_remaining`, `remaining`),
  `ui.time.toggle` (the modes a click on the time cycles through), `ui.controls.idle` (`hidden`, `progress`) and
  `ui.surface.glass.enabled`. ADR-0070 adds the sizing, fit and fill keys. `ui.progress.proximity_px` needs a
  logical-pixel unit added to the schema.
- Proximity wake, the time toggle and idle states are behaviour, so `umbra::ui` implements them once and a theme
  only sets their parameters. On touch and TV, where no pointer hovers, a track that wakes on proximity is awake
  whenever the controls are visible.
- Themes can opt into three-state progress styling by setting a positive `ui.progress.rest_height_px`.
  `ui.progress.awake_height_px`, `ui.progress.rest_opacity`, `ui.progress.near_opacity` and
  `ui.progress.show_buffered` are optional. An awake height of zero inherits the resting height. Default resting
  and near opacities are 0 and 0.2. The played line remains visible when the unplayed track is transparent.
  The lower third of the player selects the near state and an interaction with the track wakes it.
  `ui.progress.wake = always` keeps the visible controls awake. The original track uses its proximity radius.
- `ui.surface.bottom_shade.height` opts into a full-width shade anchored to the bottom of the player. The
  gradient goes from black at 0.68 opacity at the bottom to black at 0.26 opacity at 55% of its height, then
  to clear at the top. The height is a fraction of the player. A `ui.surface.bottom_shade.smallest_height`
  of zero inherits it. The optional `ui.surface.bottom_shade.rest_strength` and
  `ui.surface.bottom_shade.near_strength` multiply the opacity of the gradient and default to 1.
  The shade changes strength over 250 ms. An always-visible glass control surface takes its place.
- `ui.controls.spacing.gap_px` opts into explicit spacing for the control bar. It is the gap between the parts of a
  row. `ui.controls.spacing.button_gap_px` is the gap between buttons, `row_gap_px` the one between rows, `side_px`
  the margin at each side and `bottom_px` the one below the controls. They measure from the visible 24-pixel icon, not
  from its target. The drawing follows these values exactly, and no target widens a gap or lifts a row. A target reaches
  beyond the icon to the size of `target.minimum` where there is room. Neighbours that are closer than that meet in the
  middle of the space between them, and a target ends at the edge of the player. A target can therefore be smaller than
  `target.minimum`, but in the official themes none is below 24 pixels. The accessibility test of the web player checks
  the exact size for each theme. With this spacing the time stays white,
  and a bar in the `edge` region lies on the edge of the player with square lower corners.
- `ui.controls.spacing.captions_px` is the height at which captions rest while the controls show. ADR-0087 says how
  captions reach it. Zero leaves them directly above the controls.
- One set of values serves every size. The renderers derive the rest: smaller limits below 620 and 480 pixels, fixed
  values for a portrait player, more room for touch and 1.5 times each value on a television. A theme that had to state
  them itself would repeat the same numbers.
- `ui.controls.shadows` puts a soft shadow behind the icons, the time, the played line and the knob.
  `ui.time.separator` (`slash`, `bar` or `dot`) picks the sign between the two times.
- `ui.controls.centre_play` (`none`, `bare`, `disc` or `glass`) adds a large play button to the middle of a paused
  video. It repeats the play button of the bar, so it is not a control of its own: focus, assistive technology and
  the layouts never see it. With touch it also pauses while the controls show. A television shows it as a sign only.
- `ui.controls.captions_button` puts a subtitles button where the layout places `captions`. The button appears once the
  video has a subtitle or caption track, shows the `captions_on` icon while one shows and the `captions` icon, a little
  dimmer, while none does. It leaves a player under 480 pixels wide, an upright player and an advert, where the
  settings menu keeps the choice. It is off unless a theme or an application turns it on, so a theme written before it
  looks as it did. Only a view that draws the theme's layout offers the control.
- `ui.controls.volume_direction` (`sideways` or `upwards`) picks where the volume slider opens. `sideways`, the
  default, opens it beside the mute button, and what is in the way slides over. `upwards` opens it above the button and
  moves nothing, except where the player has no room above.
- `ui.controls.volume_side` (`layout` or `beside_play`) picks the side of the bar that holds the volume. `layout`, the
  default, keeps mute where the layout lists it; `beside_play` puts it after play. It is a new value in the theme
  format, added on 2026-12-31 with the volume of the official themes.
- `ui.controls.quality_menu` (`list` or `bars`) picks how a `panel` settings menu draws the quality levels. `list`,
  the default, is one row each. `bars` is a bar for each level, from the lowest to the highest, with Auto and what plays
  now under them, followed by the Picture and Codec choices as segmented controls. A theme sets it in the `settings`
  that it owns, and contract version 2 does not require it.
- `ui.controls.skip_feedback` (`icon`, `number` or `arrow`) picks what answers a skip by the viewer. `icon`, the
  default, keeps the seek animation of the theme. `number` writes the seconds with their sign on the side the skip went
  towards, and `arrow` draws them inside a round arrow. The material and the size follow the large play button, and the
  weight of the lines follows the height of the seek bar, so a theme states only the look. Skips in the same direction
  add up. Umbra counts them and only what the position really moved, so every player shows the same total, and no skip
  is answered in an ad break, an open menu, after an error or on a television. A theme sets it in the `settings` that
  it owns, and contract version 2 does not require it.
- `ui.progress.ad_marks` (`block` or `dot`) picks the mark of an ad break on the track. A `dot` sits in a gap of the
  track and leaves with the gap once the break has passed. `ui.spinner.size_px` sizes the spinner.
- `ui.controls.auto_hide_touch_ms` and `ui.controls.auto_hide_tv_ms` give touch and a remote control their own delay
  before the controls hide. The last input decides, so a finger on the screen of a computer gets the touch delay. The
  layout decides only until the first input. Since the
  [amendment of ADR-0106](0106-keep-player-policy-in-settings-and-presentation-in-the-theme.md#amendment-hide-delays-and-fill-2026-12-30),
  the theme decides all three delays, and an app keeps the controls on screen through the theme's `controls` option.
- `ui.controls.glass` shapes a `glass` surface behind the bottom controls. `full` fills the width of the player.
  `inset` is a rounded panel with a margin around it. `awake` is the same panel, clear at rest, lighter when the
  pointer comes near and complete while the track is awake. The bottom shade stays under an `awake` panel, because the
  controls have no other ground at rest.
- Settings do not vary with the token contexts, so the renderers cover two of them for the track, the shade, the
  shadows and the spacing. High contrast ignores the track, shade and shadow settings and draws the theme's high
  contrast tokens. A television multiplies the track heights, the knob and the spacing by 1.5.
- The shared progress projection carries these optional settings. The compiled theme stores them with its
  other settings. A zero resting track or shade height keeps the existing rendering for that part.
- Three choices of [ADR-0070](0070-size-the-player-from-a-preferred-aspect-ratio-and-fill-the-frame-through-bounded-filter-stacks.md)
  are also named members of the manifest, because every theme makes them: `fit`, `sizing` and `aspectRatio`.
  Each is the theme layer's value of one key, `ui.video.fit`, `ui.size.mode` and `ui.size.aspect_ratio`, so an
  app or a person overrides it like any other setting. A manifest that also sets one of those keys in its
  top-level `settings` is rejected. An option overlay may set them, because an option has no named members.
- Keys about trust are never themeable: `ui.theme.signature`, `ui.theme.publishers`,
  `ui.theme.trust.update_url` and `ui.theme.trust.max_age_days`, described under
  [Signatures and publishers](#signatures-and-publishers).

**Options** let an app choose among variations a theme offers. A theme declares each option it reads, with its
allowed values and a default, and attaches token files or settings to values. The app supplies values through
`ui.theme.options`, a string list of `name=value` entries. A value for an option the active theme does not declare
is kept and has no effect, like a setting on a platform where it does nothing, so an app can switch themes
without clearing its options. For a declared option, omission selects its default. Reject duplicate entries
for a declared option and values outside its list. Every default and every option overlay key must name a
declared value.

### Playback clock

[ADR-0106](0106-keep-player-policy-in-settings-and-presentation-in-the-theme.md) assigns the clock to the theme.
The optional [`clock` manifest member](../architecture/theme-bundle.md#playback-clock) supplies its initial mode
and ordered activation cycle. An option may replace the clock for one of its declared values. A bundle without
this member supplies its initial mode through the legacy `ui.time.mode` entry and may still use `ui.time.toggle`.
Both forms resolve to the same compiled representation. The attached theme supplies the clock and takes precedence
over player settings. A successful theme selection starts at its initial mode.

### One resolver

`umbra::theme` does four things, on every platform and at build time:

1. **Unpack** a bundle or read a folder, within limits: 1 MiB in total apart from fonts, 512 files, JSON nesting
   of 32, 4096 tokens, alias chains of 16 and no cycles, and 4096 path commands in an icon. Fonts and animations
   have their own limits below.
2. **Validate** against the contract: the manifest, the token types and ranges, that every semantic token and
   every `required` setting is present, that each layout places `progress` at most once and each of its
   declared slots and its `rest` slot exactly once, that every animation stays within its slot's targets and
   bounds, and that every cross-reference and default is valid.
3. **Resolve and check** a candidate in this order. Apply base files, then selected option overlays in ascending
   ASCII option-name order, then the active scheme, contrast, density, motion and dynamic-range overlays in that
   order. Within a file list, later files override earlier ones. Apply effective integrator token overrides,
   resolve aliases, map the resulting colours and check contrast as specified below. Look up the effective ambient
   filter by name and check its blur units, including any effect fallback, under ADR-0070. Resolve the
   animations of the active motion context.
4. **Publish** an immutable resolved theme. `umbra::ui` takes the layout, the animation slots and the theme's
   settings layer. The renderers receive tokens, icon paths, fonts, resolved animations, surfaces and filter
   stacks as versioned sections beside the ViewModel over the C ABI of
   [ADR-0051](0051-drive-the-headless-ui-from-one-shared-driver-and-project-it-over-the-c-abi.md).

At build and runtime registration, run steps 1 and 2 and check the default option tuple in every supported
context combination with step 3. Reject the bundle on any error. Check other tuples on demand to avoid a
product of up to sixteen values for each of sixteen options. Before every publication, including live changes to
options, contexts or overrides, step 3 must pass for the effective inputs. An embedded bundle can skip the
registration checks. A compiled theme (see "Compiled themes by default") has passed them at build time and is
selected from resolved variants. A failed selection returns its
diagnostics with the option values and contexts, leaves the previous snapshot and settings active, and
fails attachment if there is no previous snapshot.

Registration returns every diagnostic, warnings included. `lux-theme check --strict` treats every warning except
a contrast warning as an error, and the check of official themes runs in that mode. A contrast warning never
becomes an error anywhere.

- The build takes `LUX_THEMES`, a list of theme folders, which defaults to the folders `themes/index.json` lists.
  Configuration fails if a target that contains a renderer is built with an empty list. The first folder is the
  build's default theme, which `ui.theme.id` selects when it is empty. Releases therefore bundle every official
  theme, and an integrator replaces the list to ship other looks.
- The bundles of official themes are committed and checked for drift, as generated settings and tokens are, so
  an ordinary build needs no tool. A build given another folder runs `lux-theme`, a command-line tool built from
  `umbra::theme`; a cross-compiling build points `LUX_THEME_TOOL` at a host copy, which releases publish.
  `lux-theme check`, `lux-theme pack` and, from Lux 1.0, `lux-theme verify` are also what a theme author runs.
- At run time an app registers a bundle with a player's UI module and may pass the digest it expects and the
  bundle's signature. Selecting it is a `live` change of `ui.theme.id`: the resolved theme is swapped between
  two frame-coalesced snapshots (ADR-0028), and the pipeline is not touched, so playback continues. Attaching a
  UI with no theme available is a structured error; a player without a UI needs no theme.
- The JSON parser is Lux's own. The one inside `umbra/fetch/content_steering.cc` moves to `umbra/base` with depth
  and size limits, which also ends ADR-0019's wait for a JSON library. The SVG subset gets a small reader of its
  own that shares `umbra/base`'s character-reference decoding, as the TTML and MPD parsers do. The
  unpacker, the SVG reader, the resolver and the signature verifier each get a fuzz target.

#### Compiled themes by default

Amendment of 2026-12-23. Compiled themes are the supported, recommended way to ship Lux. At build time `lux-theme`
reads, validates and resolves the chosen themes, for every option value, palette and context, and the player embeds
only the result, with the theme's layouts. A default build holds no theme parser, validator or SVG normaliser.

Loading themes at run time stays supported behind the build option `LUX_THEME_RUNTIME_LOADER`, which is off by default.
It is for theme authoring with instant preview, for content management systems and visual editors, and for integrations
that accept a larger binary, a slower start, untrusted input on the device and errors at run time. The demo player, the
sample apps, the documentation examples and the npm package use compiled themes. The resolver stays single and shared:
`lux-theme` runs it at build time and the runtime loader runs the same code.
[Compiled and runtime themes](../architecture/compiled-and-runtime-themes.md) compares the two.

This replaces the statements elsewhere in this record that an ordinary player resolves bundles on the device: the
embedded official themes are compiled, and runtime registration needs the option.

### Colour output and contrast

For format 1, the resolver produces three complete SDR palettes, labelled sRGB, Display P3 and Rec. 2020.
This also applies to UI colours in the HDR context at reference white. The following rules apply to token
values and manifest colour literals alike.

1. Read finite DTCG components. RGB inputs and alpha are in [0, 1]. For OKLCH, lightness and chroma are in
   [0, 1] and hue is in degrees in [0, 360). Alpha defaults to 1. Reject values outside these ranges.
2. Map the original colour independently to each destination using the D65 conversion matrices and transfer functions in
   CSS Color Module Level 4 (sRGB transfer for Display P3, exponent 2.4 for Rec. 2020). Use binary64 and
   the [binary search with local MINDE](https://www.w3.org/TR/css-color-4/#pseudo-binsearch).
   Lightness endpoints give black and white. In-gamut colours keep their converted components. For an
   out-of-gamut colour the search reduces chroma at fixed OKLCH lightness and hue with ΔEOK 0.02 and
   epsilon 0.0001. Test encoded channels against [0, 1] with a tolerance of 0.000075 at each boundary
   and clip any such overshoot before rounding. Round encoded RGB channels to five decimal places,
   ties to even, and preserve alpha.
3. Select one palette for the whole snapshot, including aliases, shadow layers and backdrops. Use the widest
   destination that both the display and renderer support. On the web use the matching gamut media query
   and support for the corresponding CSS colour syntax. Emit only resolved RGB values in that palette,
   as `rgb()`, `color(display-p3 …)` or `color(rec2020 …)`. The sRGB palette is always available. A display
   or capability change switches the entire palette.
4. For each palette, check every contract pair and its declared backdrop using the final rounded values.
   Convert to extended encoded sRGB without clipping, composite source-over (translucent background over its
   required backdrop first, then foreground over background), decode to linear light and compute relative
   luminance with weights 0.2126, 0.7152 and 0.0722. Compare the unrounded ratio
   `(lighter + 0.05) / (darker + 0.05)` with the threshold of the pair's role. Where a translucent backdrop lets the video through,
   measure over a black and a white frame and take the lower ratio. All three palettes must pass. This
   covers values published by Lux. Host CSS that restyles a control is outside the resolved snapshot.

The thresholds are the WCAG 2.2 level AA minimums and nothing stricter. The contract gives every pair one role:

| Role | Covers | Error below | Warning below |
|------|--------|-------------|---------------|
| `text` | Body text: labels, the time display, titles and menu entries | 4.5:1 | 7:1 |
| `large_text` | Text of at least 24 logical pixels, or 18.66 logical pixels at weight 700 or more | 3:1 | 4.5:1 |
| `graphic` | Icons, the progress track and its played part, and focus indicators | 3:1 | none |
| `exempt` | Decorations, disabled controls, the ambient fill and glass tints | none | none |

- A `large_text` pair is checked as `text` in any density where the resolved size and weight fall short of the
  definition.
- A ratio between the level AA and level AAA values is a warning and never rejects a theme.
- An error names the rule, the two tokens, the backdrop, the ratio found, the ratio required, the palette and the
  option values and contexts, so an author can see which pair to change and why.

For example, an option overlay can change a `text` foreground alias to `oklch(76% 0.27 220)` over opaque
`#484848`. The sRGB and Display P3 palettes pass at about 4.556 and 4.554. The
Rec. 2020 foreground is `color(rec2020 0.38101 0.78197 1)` and the pair fails at about 4.451. Reject the
selection even on an sRGB device, so that a theme is valid on every device or on none. The build tool, runtime
resolver and playground must agree on this vector.

### Renderers

- Renderers keep typed access. The generators emit identifiers for tokens, icons and controls from the contract,
  and stop emitting values. A renderer asks the resolved theme for the value of an identifier.
- **Web.** The resolved tokens become the existing `--lux-*` custom properties in one constructed style sheet on
  the shadow root, and icons are built as SVG elements through the document API. Both work under
  `style-src 'self'` and `img-src 'self'`, as measured in the research note, so a runtime theme needs no change
  to a page's content security policy and no `innerHTML`. Page styles on the host element still outrank the
  theme, which is the integrator layer in CSS form.
- **Desktop.** The renderer draws the theme's icons and decorations into a coverage atlas when a theme is
  activated, instead of embedding one signed-distance-field atlas. Its rasteriser must accept curves, which
  today's icon generator rejects, and strokes, gradients and clip paths.
- **SwiftUI and Compose** draw icon paths with their native path types and read tokens from the resolved theme.

### Playback statistics

The player supplies one local playback history to renderers. A renderer enables
it on its player's control sequence when local statistics are available.
This is independent of `qoe.enabled`, which controls the metrics model.
Themes choose presentation through the statistics style slot when it becomes
available. The history belongs to the player, so changing themes does not reset
it.

### Volume popover

The theme chooses the side of the bar that holds the volume and whether the slider opens sideways or upwards, so
the four positions of the official themes need no renderer change. The renderers draw the slider as a short piece of the
theme's seek line and open it only on request. TV layouts of a theme show neither mute nor a slider.
[Volume](../architecture/ui.md#volume) describes the behaviour.

### Icons and decorations

- **Lux icons.** A theme may replace every Lux glyph. The contract embeds Lux-owned artwork on a 24-unit grid
  for every replaceable ID. A community theme that omits one uses the embedded glyph and receives a warning.
  Official themes provide every replaceable glyph. Existing IDs keep their meanings.
- **Platform route controls.** The contract reserves `airplay` and `cast` for top-level controls. The renderer
  observes platform availability and placement rules, including when a narrow layout moves other controls into
  an overflow menu. Each available button opens its platform picker or dialog directly. Its glyph, connection
  states and animations belong to the platform. The validator rejects either ID as an icon, decoration or
  source of path or clip geometry. Both IDs are outside icon fallback and the official-theme completeness check.
- The optional `routeControls` map accepts only `airplay` and `cast`. For each, `tint` and `activeTint` refer
  to colour tokens and `size` to a positive dimension token for the button box. The resolver checks their
  types and values after overlays. Renderers apply only the tints and size supported by the platform, preserve
  its minimum hit area and use its defaults for omitted properties. The existing icon contrast rule applies
  to theme-supplied tints in their respective states.
- Icons and decorations are SVG in a strict subset: `svg` with a `viewBox`, `g`, `path`, the basic shapes,
  `defs`, `linearGradient`, `radialGradient`, `stop` and `clipPath`. Shapes are filled, with `fill-rule`, or
  stroked, with a width, cap, join, mitre limit, dash array and dash offset. An `id` on a shape names a **part**
  that an animation can target.
- Paint is `currentColor`, which is the colour of the control, `none`, or a gradient in the same file. A
  `data-token` attribute on a shape or a stop names the colour token that paints it. A literal colour is
  rejected, so every colour a theme draws passes through its tokens, schemes, gamut mapping and contrast pairs.
- Text, images, filters, masks, patterns, styles, scripts, animation elements, links and external references
  are rejected. `lux-theme pack` normalises shapes to absolute move, line, cubic curve and close commands.
- There is no raster asset of any kind.

### Animation

A theme animates through data: tracks of keyframes over vector properties. Lux ships the primitives below and no
preset, effect or ready-made animation. Official themes use the same primitives as any other theme, and their
animations live in their folders, not in the player.

**Slots.** The contract names the moments a theme can animate. `umbra::ui` decides when a slot plays; the theme
decides what plays. A theme assigns at most one animation to each slot, and an empty slot plays nothing.

| Slot | Kind | Plays when | Targets |
|------|------|------------|---------|
| `controls.show`, `controls.hide` | transition | The controls appear or hide | Each region and, for staggering, its items |
| `loading` | loop | A source is loading before its first frame | The `spinner` icon, its parts and decorations |
| `buffering` | loop | Playback has stalled | The `spinner` icon, its parts and decorations |
| `playPause` | transition | The play control changes between `play` and `pause` | The control's icon and its parts |
| `volume` | transition | The volume control changes among its three icons | The control's icon and its parts |
| `captionsToggle` | transition | Captions are turned on or off | The control's icon and its parts |
| `fullscreenToggle` | transition | The player enters or leaves full screen | The control's icon and its parts |
| `seek` | transition | A step seek by key, button or double tap | The `seek_back` or `seek_forward` feedback icon, its parts and decorations |
| `scrub` | transition | Scrubbing starts or ends | The knob, the track and the time preview |
| `error` | transition | An error message appears | The `error` icon, its parts and the `centre` region |

Each transition has a defined direction:

- `controls.show` and `controls.hide` are separate animations, and each plays forwards.
- `playPause`, `fullscreenToggle`, `captionsToggle` and `scrub` play forwards for the first change (play to
  pause, entering full screen, captions on, scrubbing starts) and backwards for the opposite one.
- `volume` plays forwards for every change among its three icons. In `path` and `clip` keyframes the reserved
  names `from` and `to` stand for the outgoing and the incoming icon, and `volume` accepts only those two names.
- `seek` and `error` play forwards each time. For a seek backwards the player mirrors horizontal offsets and
  origins.

At either end of a transition, a target that is drawn in the state reached must be at rest: full opacity, no
offset, a scale of 1, a rotation that is a multiple of 360 degrees, the outline of that state's icon, an
untrimmed stroke and its token colours. A target that is not drawn in that state, such as a hidden region or the
time preview after scrubbing, may end anywhere. A renderer that skips an animation therefore still shows the
right state.

**Primitives.** A track animates one property of one target through 2 to 16 keyframes.

| Property | Value | Bound |
|----------|-------|-------|
| `opacity` | A number | 0 to 1 |
| `translate` | Horizontal and vertical offsets, as fractions of the target's box | −2 to 2 |
| `scale` | Horizontal and vertical factors | 0 to 4 |
| `rotate` | Degrees about the track's origin | −1080 to 1080 |
| `path` | The name of an icon or decoration whose outline the target takes, which is a path morph | Matching topology |
| `trim` | The start and end of a stroke as fractions of its length, which is a stroke draw | 0 to 1 |
| `dash_offset` | The offset along a dashed stroke, in view box units | −1000 to 1000 |
| `clip` | The name of a decoration used as the target's clip path; it morphs like `path` | Matching topology |
| `fill`, `stroke` | A colour token | Interpolated in OKLCH |
| `stop_color`, `stop_offset` | The colour token or the position of one gradient stop | Interpolated in OKLCH; 0 to 1 |

- Every primitive acts on vector content. No raster operation, such as a blur, a channel offset or a pixel
  displacement, is an animation primitive. Filters stay static and belong to ADR-0070.
- Two sources have **matching topology** when, after the packer has normalised them, they have the same parts by
  `id` and each pair of parts has the same number of subpaths with the same number of segments and the same
  closure. A morph interpolates control points linearly. A morphing part has at most 256 segments.
- **Timing.** An animation has a duration, an optional delay and its tracks. A keyframe has an offset from 0 to
  1 and an optional easing towards the next keyframe: `linear`, a cubic Bézier curve as four numbers, a motion
  token, or a spring with a stiffness, a damping and a mass. A spring shapes the one segment from its keyframe
  to the next. A track over several targets can stagger them: target *n* starts *n* times `stagger_ms` later,
  up to 400 ms. `duration_ms` is one pass, and a loop either repeats its pass or alternates forwards and
  backwards.
- A colour keyframe names a token, never a literal. The colours at rest are covered by the contrast pairs, and
  the validator also checks every colour keyframe of a loop against its target's pair, because a loop has no end
  state.
- Nothing in an animation is an expression. It cannot read a variable, the time, the pointer or the playback
  position. Values that follow input, such as the played part of the track, stay settings and tokens.
- **Bounds.** At most 16 tracks in an animation. The delay and duration of a transition total at most 2000 ms,
  and stagger adds at most 400 ms. A loop's pass lasts from 250 ms to 10 s. No animation or reduced variant may
  flash more than three times in any second, where a flash is a pair of opposing changes of opacity or
  lightness, as in WCAG 2.2. Animation moves what is drawn and never the layout box, the hit target or the focus
  ring, and drawing is clipped to the player.

**Reduced motion.** In the `reduced` context of ADR-0019's `motion` modifier, a slot plays its `reduced` variant
if the theme gives one and nothing otherwise: a transition jumps to its end state and a loop shows the static
icon. A `reduced` variant may only use `opacity`, `fill`, `stroke` and `stop_color` tracks, lasts at most 200 ms
as a transition and has a period of at least 1000 ms as a loop. The validator enforces this, so a theme cannot
ignore the preference. The announcements `umbra::ui` makes for loading and buffering do not depend on any of it.

**Resolution and playback.** The resolver turns each animation into a form that leaves the platforms nothing to
interpret differently. Every keyframe gets an explicit offset. A token easing becomes its curve. A spring
becomes its unit step response over its segment, sampled at up to 64 points. A colour track is sampled
along its OKLCH path and mapped into the snapshot's palette, with enough keyframes that interpolating the
encoded values stays within ΔEOK 0.02 of that path. Morph sources are paired part by part.

`umbra::ui` publishes when a slot starts and the states it runs between in the ViewModel, on its own clock, so
tests drive animation with the fake clock. The frames in between are never snapshots. Each renderer plays the
resolved form with its platform's animation engine where that engine reproduces it, and evaluates it for each
frame where it does not:

- **Web.** The Web Animations API on SVG elements built through the document API, which works under
  `style-src 'self'`. Chromium animates the path `d` property and WebKit does not, so the renderer evaluates a
  morph in script on WebKit.
- **Apple.** Core Animation keyframe animations on shape layers, which interpolate paths of matching topology and
  trim strokes natively.
- **Android.** Compose's animation interfaces over vector paths, which morph paths with matching commands and
  trim them.
- **Desktop.** The renderer evaluates the tracks and redraws the animated part into its atlas each frame.

Animation is decoration and gives way as the ambient fill does. Under the low-memory profile, a power-saving or
thermal condition, or after a late video frame during an animation, transitions jump to their end and loops
show the static icon. Nothing animates while the controls are hidden or the player is not visible, apart from
`loading`, `buffering` and `error`.

The spike measured twelve 48-pixel icons animating at once over 1080p video at 60 frames per second. Chromium 159
and WebKit 27.2 both held a 16.67 ms frame interval for every primitive, and the script morph cost 0.1 ms a
frame. On desktop, morphing and redrawing a 24-curve path took 8 µs at 96 pixels and 58 µs at 288 pixels on one
core of an Apple M5 Max. Phones, televisions, Android, Linux and Firefox were not measured.

An optional converter, `lux-theme import-lottie`, can later turn a safe subset of a Lottie file into tracks:
shape layers with transform, opacity, path, trim, fill, stroke and gradient keyframes. It rejects expressions,
images, text, effects, mattes and time remapping. It runs on the author's machine, and the player never contains
a Lottie runtime.

### Fonts

Every piece of interface text resolves its font in one order:

1. the theme's bundled font, only if the theme declares one and it passes the checks below;
2. the inherited font: on the web, the font the page gives the player element; in a native app, the font the
   app registers with the UI module;
3. the system interface font: on the web `Inter, -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif`, that is
   Inter where it is installed and otherwise the platform's interface font, with nothing downloaded; on the desktop
   the Inter that the UI module embeds, or the system font the app registers, and then the fonts the system has.

A character the first font lacks falls to the next, so a title in another script still renders.

The official themes name their own order, `["system"]`, at weight 500 (their `typography.font_weight.regular`), so
their time, chapter and preview text, menus, errors, notices, statistics, ad band and live label are a sans-serif on
any page. They leave out the inherited font on purpose. A theme can still start with `inherit`, and an app that wants
the page's font can still choose it.

- A DTCG `fontFamily` token is a list drawn from three kinds of entry: a key of the manifest's `fonts` section,
  `inherit` and `system`. It must end with `system`, and the contract's default is `["inherit", "system"]`. A theme
  cannot name an installed font, so it cannot be used to find out which fonts a device has.
- A `fonts` entry names the family, up to four face files (WOFF2, OTF or TTF, static or variable), an SPDX
  licence expression and the path of the licence text in the folder. A theme has at most two families and four
  faces in total. A missing or empty licence file is an error. The licence policy of
  [ADR-0014](0014-dependency-and-licensing-policy.md) applies to the fonts of official themes.
- **Sanitising.** On every renderer, the web included, a bundled font passes through the OpenType Sanitizer and
  the rules below on hinting, glyph count, size and embedding before a text stack sees it, and the text stack
  receives the sanitiser's rewritten font, never the original bytes. `lux-theme pack` applies them and stores
  the rewritten font, so the fonts of an embedded bundle are registered as stored. A runtime bundle is
  untrusted, so the player applies them again at registration. A font that fails is dropped with a warning and
  the order above continues with the inherited font. The theme still loads.
- **A build without the sanitiser** registers no font from a runtime bundle: each is skipped with the warning
  `font_sanitiser_unavailable`, and the text uses the inherited font. The fonts of embedded bundles are not
  affected. `LUX_THEME_FONTS` links the sanitiser into the player. It is on by default in native builds and off
  in the WebAssembly build until the size it adds there is measured against the limits enforced in CI, and an
  integrator may turn it on.
- **On the web** the renderer hands the checked font to the browser as a `FontFace` built from memory. In the
  spike such a font loaded and applied under `default-src 'none'` with no `font-src`, in Chromium and in WebKit.
  The browser's own handling of web fonts is not counted as the check: WebKit does not use the sanitiser, and no
  browser applies the rules below, so relying on it would make the same bundle safe to load in one renderer
  and unchecked in another.
- **No hinting.** The sanitiser keeps hinting programs and does not validate glyph instructions. A hinting
  program is a program, so a font with an `fpgm`, `prep` or `cvt` table or with glyph instructions is rejected,
  and the packer strips them. The sanitiser's defaults already drop bitmap glyph tables and the `SVG` table, so
  glyphs are outlines only. A font whose `OS/2` table forbids embedding is rejected.
- **Limits.** A face is at most 256 KiB as stored, 1 MiB unpacked and 2048 glyphs, and the faces of a theme total
  at most 512 KiB as stored. The stored sizes are checked before the sanitiser runs.
- **Subsetting.** `lux-theme pack` subsets each face with HarfBuzz's subsetter to the Unicode ranges the manifest
  declares, by default Basic Latin, Latin-1 Supplement and General Punctuation, and keeps the layout features the
  manifest lists and always `tnum`. The SIL Open Font License treats subsetting and conversion as modification,
  so a font with a reserved name must be renamed, which the packer reports. Official themes keep their fonts
  within 128 KiB in total.
- **Timecodes always use tabular figures**, whichever font is chosen, and a theme cannot turn this off. The
  renderer requests the `tnum` feature. Where the font has none, it sets each digit in a cell as wide as the
  font's widest digit, so the time display never changes width as it counts.
- **Dependencies.** The OpenType Sanitizer (BSD-3-Clause, with zlib and the WOFF2 and Brotli decoders) is linked
  into `lux-theme` always and into the player behind `LUX_THEME_FONTS`. The HarfBuzz subsetter is linked into
  `lux-theme` only. A font sanitiser is not something to write internally under ADR-0059: this one guards every
  web font in two browsers and had its latest release in August 2026.

### Settings menus

Contract version 2 adds the optional `settingsMenu` member. `panel` is the default and uses a compact
two-level menu. `list` uses a full-height menu with categories and choices in two columns. `sheet`
uses a glass sheet and `drawer` opens from the side. These are theme presentation choices shared by
settings and other panels that use the menu.

A theme with a menu style lists quality, audio, subtitles and speed in that order, and the speeds 0.5×, 1×, 1.25×,
1.5× and 2×, with a row for another speed only while an app uses it. Its rows and headers have fixed
sizes that may be smaller than `target.minimum`, but no smaller than 24 pixels: in the panel a row is 29 pixels high
and a header 32, both 42 with touch, and a television draws them 1.5 times as high. A theme on contract version 1 keeps
the built-in menu, whose rows are at least `target.minimum` high.

`sheet` and `drawer` show every section on one page instead of a list of submenus. Up and Down move between the
sections, and Left and Right move across the choices of one and on into the next. Audio and subtitles with more than two
choices are a single button that opens a page. A pick leaves the menu open. Their choices are about 25 pixels high with
a pointer and at least 42 with touch. Two are lower with a pointer: the segmented buttons of a drawer are 22.9 and the
speeds of an upright sheet 23.5. A television does not enlarge them: it fills the focused one with white. Panels of
plug-ins keep their pages in the look of the theme. The UI machine only takes this shape for a view that says it draws
the theme layout, which the web player and the desktop interface do. The other views keep the paged menu.

Four forward transition slots cover the lifecycle.

| Slot | Moment | Targets |
|------|--------|---------|
| `menu.open` | The menu appears | `menu`, `menu.header`, `menu.categories`, `menu.page`, `menu.rows` |
| `menu.page` | The menu changes page | `menu`, `menu.header`, `menu.categories`, `menu.page`, `menu.rows` |
| `menu.choice` | The selected choice changes | `menu.selection` |
| `menu.close` | The menu disappears | `menu`, `menu.header`, `menu.categories`, `menu.page`, `menu.rows` |

Targets name roles shared by menu pages. A menu track can use opacity, translation, scale or rotation.
Open, page and choice tracks end at rest. Close tracks start at rest. Missing slots and all four slots
under reduced motion resolve to no animation. A menu slot cannot declare a reduced variant.

The resolved `theme_animations` section carries the style and active tracks in both runtime and compiled
themes. Version 2 also adds `captions_on`, `stats`, `copy`, `arrow_up`, `arrow_down`, `arrow_left`,
`arrow_right`, `check`, `chevron`, `back` and `close`. The existing `captions` icon represents captions
off. Older themes keep the panel, and missing icons introduced after a theme's declared contract version
use their embedded artwork without a diagnostic. A theme that supplies a menu style, a menu transition
or any of the new icon overrides declares a minimum contract version of 2.

### Statistics

Contract version 2 also adds the optional `statistics` member. `surface` is the ground the statistics panel stands on:
`box`, the default, is a dark rounded box; `bare` is white text over a shade that fades into the picture; `glass` is a
frosted box; and `corner` sits flush in the top left corner. `inSettings` adds a Statistics row to the settings menu and
is off by default. The rows and graphs are the same in every theme, and a theme cannot turn statistics on or off: that
stays with the application and its `ui.statistics.enabled` setting. A theme that sets the member declares a minimum
contract version of 2. The resolved `theme_animations` section carries both values.

### Playback card styles

Contract version 3 adds the optional `cardStyles` member. Its `error` and `notice` slots each accept `panel`,
`list`, `sheet` or `drawer`. A card without an explicit style follows `settingsMenu`, using the built-in panel
for contract version 1. The error choice also styles the error details. The notice choice styles playback notices,
including the notices when a connection drops and returns. The loading ring and reconnecting label still use the
theme's play button placement and its `detailed` flag.

Web and desktop read the explicit choices as `error_style` and `notice_style` in `theme_animations`. Runtime
and compiled themes omit these fields when the manifest omits the corresponding slots. The shared card layouts
apply their existing responsive and reduced-motion rules to the chosen styles.

### Identity, versions and compatibility

- `format` is the major version of the folder layout; a player rejects a format it does not know.
- `requires.contract` is the contract version a theme was written for. The contract only grows within a major
  Lux release: new tokens come with a contract default alias, new controls land in the `rest` slot, new icons
  come from the default icon set, new animation slots stay empty, and new `required` settings are not added. A
  renamed token keeps its alias for a minor release, as ADR-0019 already requires. A theme written for contract
  *n* therefore loads on every later player of the same major release, and a theme that needs a newer contract
  than the player has is rejected.
- A player holds one bundle for each `id`. Registering another bundle with the same `id` replaces it only when
  the publisher is the same and the version is not lower, unless the app says otherwise as described below.
- Store rules: a theme is data, not code, so downloading one does not fall under the rules against downloaded
  code. The research note records the reasoning and its limit.

### Signatures and publishers

Validation is the safety boundary: a theme is bounded data that cannot execute or fetch, whoever wrote it. A
signature answers a different question, which is who published this bundle. An unsigned theme that validates
still loads.

**What is signed.** The bytes of the `.lux` bundle. The signature is a Sigstore bundle in a file beside it,
`<id>-<version>.lux.sigstore.json`, which holds the signing certificate, the signature over the bundle's
SHA-256 digest, the transparency log entry with its inclusion proof and checkpoint, and the evidence of the
signing time. Each released version is signed separately, so each has its own entry in the public Rekor log and
a theme's history can be audited by anyone. The stock `cosign verify-blob` command checks the same two files.
Lux runs no log and no certificate authority: both are the public Sigstore instance of the OpenSSF.

**Who can sign.**

- **Official themes** are signed only by the release workflow of this repository, running on a protected version
  tag, with the identity token GitHub gives that run. There is no stored secret to steal. Whoever can push such
  a tag can sign, and a certificate cannot prove the tag was protected, so the badge is exactly as strong as the
  repository's tag ruleset and its list of people allowed to bypass it. Signing starts with Lux 1.0, as the
  rollout below describes.
- **Community themes** are signed by a workflow in the author's own repository, which the template repository
  provides. The certificate then names that repository and its owner, and the player shows
  `github.com/<owner>`.
- A **publisher identity** is what the player compares and remembers. For a workflow certificate it is the token
  issuer with the numeric identifier of the repository's owner; the owner's name is only what is displayed. For
  a person it is the token issuer with the email address. A certificate's subject is not the identity, because
  it contains the tag and changes with every release. The UI module reports each identity as one string, the
  issuer, a space and the identifier or address, and `ui.theme.publishers` lists strings in that form. An
  unsigned or embedded bundle has no identity.
- An author can also sign on their own machine with `cosign sign-blob`, signing in with a GitHub or Google
  account. The certificate then carries that account's email address, not a GitHub name, and the address stays
  in the public log for good. The author guide says so and recommends the workflow.

**What the player pins.** Every build embeds a **trust snapshot**, one JSON document with four parts:

1. the Sigstore trusted root: the certificate authority, the certificate transparency log keys, the Rekor log
   keys and the timestamp authority, each with the period it is valid for;
2. the official identity: the token issuer `https://token.actions.githubusercontent.com`, the release workflow's
   path, the numeric identifiers of this repository and of its owner, a GitHub-hosted runner, and the reference:
   `refs/tags/v*` for themes and snapshots, or `refs/tags/trust-*` for a snapshot alone;
3. the revocation list;
4. a sequence number and the time it was issued.

The official identity is matched on the numeric identifiers in the certificate, not on names. A renamed or
re-registered account therefore cannot inherit the badge, and neither can another repository that calls a
workflow of this one, because a certificate issued to a called workflow names the caller's repository.

**Verification** happens offline, in `umbra::theme`, in six steps:

1. The digest of the bundle equals the signed digest, and the signature verifies under the certificate's key.
2. The signing time is established from the log's signed entry timestamp, or from an RFC 3161 timestamp whose
   imprint is the hash of this signature and whose authority is in the snapshot. The device's clock is not
   consulted.
3. The certificate chains to an authority in the snapshot, its embedded certificate timestamp verifies against a
   certificate log key in the snapshot, and the signing time lies within the certificate's ten-minute life.
4. The Rekor entry records this signature, this certificate and this digest, and its inclusion proof and
   checkpoint verify against a log key in the snapshot.
5. Every authority and key used in steps 2 to 4 was within its validity period in the snapshot at the signing
   time.
6. The publisher identity is read from the certificate and compared with the official identity, the revocation
   list and the highest version seen.

The result is one of four publisher states, which the UI module reports for every registered theme and any
theme picker that Lux draws shows:

| State | Meaning |
|-------|---------|
| `embedded` | The bundle is part of this build. The app vouches for it and no signature is involved |
| `lux_official` | The signature verifies and the identity is the official one |
| `verified` | The signature verifies; the state carries the identity, such as `github.com/<owner>` or an email address |
| `unverified` | No signature, or one that could not be evaluated |

**Failure modes.**

| Situation | Result |
|-----------|--------|
| No signature | Loads if it validates, as `unverified` |
| The digest, signature, proof or signing time contradicts the bundle | Registration fails with the reason. A broken signature is never downgraded silently |
| The certificate or log is not in the snapshot, as when the snapshot is older than a key rotation | Loads as `unverified` with the reason `issuer_unknown`. Removing the signature would give the same state, so this hands a forger nothing |
| The bundle's digest is revoked | Registration fails, signed or not, and a bundle registered earlier in this process is withdrawn at the next selection |
| The version or the identity of a signed bundle is revoked | Registration fails. An unsigned copy is caught by its digest, which a version entry lists |
| A lower version than the highest verified for the same `id` and identity | Registration fails as a rollback unless the app passes an explicit downgrade, which it does only on a person's choice |
| Same `id`, different identity, or an unsigned bundle for an `id` held by a verified one | Registration fails unless the app passes an explicit change of publisher |
| No network | Nothing changes. Verification needs none, and the snapshot in use stays in use |
| The snapshot is older than `ui.theme.trust.max_age_days` by the device's clock | `verified` and `lux_official` are reported as `unverified` with the reason `trust_stale`. This is the one use of the device's clock; it can lower a state and never raise one, and the default of 0 turns it off |
| `ui.theme.signature` is `required` | Only `embedded`, `lux_official` and `verified` themes load. `ui.theme.publishers`, when not empty, narrows `verified` to the listed identities |

An embedded bundle is never checked against the revocation list or the version history: the build is the
authority for what it contains. The highest verified version for each `id` and identity is kept in the port's
preference storage; where a port has none, the protection lasts for the life of the process.

**How trust updates.** Sigstore distributes its roots through TUF. The player does not contain a TUF client. TUF
timestamps expire after a week and the root after about half a year, a player has no trusted clock and may be
offline for months, and a client would make every app depend on a third party's server. Instead a workflow in
this repository runs an official Sigstore client's TUF update and writes the result into the snapshot, and each
release embeds the current snapshot. At run time a newer snapshot is accepted only when its own signature
verifies as official against the snapshot the player already holds and its sequence number is higher. Trust
therefore starts from the build and moves forward link by link.

- **Recovery after time offline.** The age limit governs theme badges and admission. To authorise a snapshot update,
  check the candidate's signature evidence at signing time against the currently trusted snapshot, including
  its official workflow identity, permitted tag, applicable revocations and required signatures. Use this
  update check even when themes report `trust_stale`. Only an authenticated candidate with a higher sequence
  number can replace the current snapshot. Evaluate theme policy again against the accepted snapshot before
  the next selection.
- **Key rotation.** The workflow issues a snapshot whenever Sigstore's roots change, while the outgoing keys
  are still valid, and keeps every snapshot. An update is the chain of snapshots after the one the player holds,
  applied in order, so a player that was offline through a key rotation still catches up.
  For example, a player with stale snapshot 5 can accept snapshot 6 signed under the keys in 5, then snapshot
  7 signed under the keys in 6. If 7 fails verification, 6 remains current. If 6 is itself stale, the age
  limit still applies to themes.
- **Urgent changes.** A revocation or a root change does not wait for a Lux release: the release workflow, run
  on a protected `trust-*` tag, publishes a snapshot and nothing else.
- **Persistence.** The player keeps the newest accepted snapshot in the port's preference storage and starts
  from whichever of the stored and the embedded one has the higher sequence number. A port without storage
  starts from the embedded one each time.
- **Delivery.** An app hands the player a chain through the UI module, or sets `ui.theme.trust.update_url`,
  which is empty by default so that the player makes no request the app did not ask for.

**Revocation.** Sigstore certificates live for ten minutes and are never revoked, so revocation is Lux's own
list in the snapshot, published by the same release workflow. An entry names a bundle digest, an `id` with one
version or a range of versions for one identity, or a whole identity, and gives a reason and a date. A digest
entry stops a bundle from loading whether or not it is signed. A version entry also lists the digests of the
releases it covers, taken from the log, so removing the signature does not get a revoked release past the list.
An identity entry stops that publisher's bundles from showing as verified; it cannot name bundles nobody has
seen, which then load as any unsigned theme does.

**Post-quantum.** The public Sigstore instance signs with ECDSA and offers no ML-DSA signature, so a theme
signature is not post-quantum at Lux 1.0. The gap is recorded in
[Cryptography](../architecture/cryptography.md). It does not hold up signing, because a forged signature can
only mislead about the publisher: validation does not depend on it. The migration path is a second signature
beside the first, never in place of it.

- **What.** Once `CryptoProvider` verifies ML-DSA (FIPS 204), the release workflow adds an ML-DSA signature
  over the same digest to every official bundle and every trust snapshot. It is a second file beside the
  bundle, told apart from the Sigstore bundle by its media type, so `cosign verify-blob` keeps working on the
  first and a player that does not know the second ignores it.
- **Both must hold.** The trust snapshot gains the ML-DSA public key. A player whose snapshot carries one
  reports `lux_official` only when both signatures verify, and a bundle with the official identity and no
  second signature is `unverified`. The Sigstore identity alone then no longer earns the badge, and neither
  does the ML-DSA key alone, so a leak of that key forges nothing while ECDSA stands.
- **The key.** This is the one long-lived private key in the design, which is why it is not part of Lux 1.0:
  Lux runs no key infrastructure for the first release. Where the key is kept, how it rotates through the
  snapshot chain, the parameter set, and whether releases signed before it existed are signed again are decided
  by the ADR that adds the signature. The candidates for keeping it are a secret that only the protected-tag
  environment of the release workflow can read, a key service that signs only for that workflow's identity
  token, and an offline key.
- **Community themes** get no second signature, because that would need the registry of author keys that S3
  avoids. They become post-quantum when Sigstore does.
- **Sigstore's own plan** is a separate post-quantum instance, targeted for the middle of 2027, in which a log
  proof takes the place of the certificate, while today's instance keeps running until about 2029. Nothing here
  depends on it. If it is in service when the second signature is built, the same ADR compares the two, and its
  bundle form is accepted only after a review of its own.

**What it needs.** `CryptoProvider` gains signature verification for ECDSA P-256, ECDSA P-384 and Ed25519 and
the SHA-384 hash, which changes the port contract. No C or C++ Sigstore client exists, so the readers for DER,
X.509 certificates and timestamp tokens are Lux's own, in `umbra/base`, each with a fuzz target. The verifier sits
behind `LUX_THEME_SIGNATURES`. Without it a signed bundle loads as `unverified`, and requiring signatures is a
configuration error.

### Rollout

1. **With the theme engine.** Bundles are unsigned. Official themes are trusted because they are compiled into the
   build through `LUX_THEMES`, and report `embedded`. Every runtime bundle reports `unverified`, and an app can
   still pin the digest it expects.
2. **Before Lux 1.0.** The verifier, the trust snapshot, `lux-theme verify`, the template repository's signing
   workflow and the author guides. The issue that builds the verifier first checks which Sigstore instance and
   bundle form are current.
3. **At Lux 1.0.** The release workflow signs every official bundle and the first trust snapshot, and the
   release build embeds that snapshot.
4. **Afterwards.** The ML-DSA signature on official bundles and trust snapshots, once `CryptoProvider` verifies
   ML-DSA and a separate ADR has settled where its key is kept.

### Full screen on Apple platforms

The SwiftUI renderer hosts the platform route controls alongside Lux's themed views in native full screen.
`AVPlayerViewController` is never used, so there are no system controls to fall back to.

- **Presentation.** Native full screen keeps ADR-0040's own container: the player view moves into a full-screen
  controller owned by Lux, and the same renderer and resolved theme keep drawing. On iPad the container fills the
  scene, not the display, so Split View and Stage Manager behave like any resize.
- **Rotation.** The full-screen controller declares its supported orientations and requests the geometry update;
  `ui.fullscreen.lock_orientation` applies. tvOS does not rotate.
- **Safe areas, the notch and the Dynamic Island.** The renderer reports safe-area insets with the viewport.
  Regions lay out inside them. The picture and the fill use the full bounds, so the fill, not black bars, shows
  beside the island in landscape. An `edge` region draws to the physical edge and keeps its touch target inside
  the safe area, and the controller defers the bottom system gesture and hides the home indicator while the
  controls are visible, so scrubbing does not leave the app.
- **Picture in Picture.** ADR-0040's suspend-and-restore is unchanged. The Picture in Picture window is drawn by
  the system and cannot be themed; the theme returns with the controls when it ends.
- **AirPlay.** The renderer hosts `AVRoutePickerView` directly. The system supplies the audio or video glyph
  and route list. During AirPlay video through the `AVPlayer` capability of
  [ADR-0045](0045-render-apple-playback-from-sample-buffers-with-an-avplayer-capability-in-m7.md), the device
  keeps the themed controls over a themed placeholder while the picture plays remotely.
- **tvOS.** The player is always a full window, and focus follows `umbra::ui`'s focus graph, which comes from
  the theme's `tv` layout. If ADR-0028's escape hatch for tvOS is taken, the system focus engine moves focus over
  the same themed controls and reports each change back.
- **Safari on iPhone.** ADR-0040's pseudo-fullscreen keeps Lux's controls and therefore the theme. The opt-in
  `native_video` mode is the one presentation where the system draws the controls and the theme does not apply.

### What this supersedes

- ADR-0019's *Runtime themes* section and the implementation contract's runtime theme proposal: the theme folder
  replaces the token-map document, and one loader in Umbra replaces a loader per SDK. Token overrides by an
  integrator remain, as the integrator layer above the theme.
- ADR-0019's generated token values in CSS, TypeScript, Swift, Kotlin and C++: the generators keep the
  identifiers and the reference documentation.
- ADR-0019's modifier name `theme`, now `scheme`.
- ADR-0017's precedence list, which gains the theme layer, and its schema, which gains `themeable`.
- ADR-0030's statement that desktop styling comes only from generated C++ tokens: it comes from the resolved
  theme through generated identifiers. Its signed-distance-field icon atlas becomes a coverage atlas that can
  hold strokes, gradients and animated parts, and its one bundled font becomes the desktop application's
  inherited font in the font order above.
- Theme output follows the colour rules above. The generated-token proposal in #1682 can share mapping test
  vectors with the resolver independently of its rules for generated style sheets.

### Amendment — scroll routing

The optional themeable setting `ui.scroll_on_line` lets a theme or application select `both`, `seek`, `volume`
or `none`, with `both` as the default. Web and desktop renderers apply this policy to wheel and trackpad input;
direct touch seeking remains available in every mode. The former `ui.seek_on_horizontal_scroll` key remains
readable for compatibility: an explicit `true` maps to `both`, an explicit `false` maps to `volume`, and an
explicit `ui.scroll_on_line` value takes precedence.

### Amendment, 2026-12-31: the official set replaces the first three themes

The first three themes are removed, and their identifiers are not reused. Daylight, Comet and Laser serve their
respective purposes. `dawn` is first in `themes/index.json`, so an empty `ui.theme.id` selects it on every platform.
The token sources formerly held by the original default move to `tools/design/tokens/`; they feed the generated token
outputs and are not a theme.

An identifier that no theme of the build or the application holds, such as one that an application saved before this
change, draws the default theme when a UI is created, and the selection report says that the request was not applied.
No code names a removed identifier. The other refusals are unchanged: a signature that is required and missing, or a
theme that cannot be resolved, still fails the call in the C ABI. The drawing code that works without a theme remains
only as the fallback for a theme that cannot be loaded.

### Amendment — HDR range control

Detailed themes put an HDR pill first in the trailing controls when both HDR and SDR renditions are playable.
Its pressed state follows the active rendition. Activating it selects SDR when HDR is playing, or returns to
automatic range selection when SDR is playing. The pill is hidden during ads, below 620 px on landscape bars,
and on upright live and inline bars. The picture-range intent extends the existing UI ABI under
[ADR-0051](0051-drive-the-headless-ui-from-one-shared-driver-and-project-it-over-the-c-abi.md).

## Consequences

**Positive**
- Player code holds no look, and the default look is a folder anyone can read and copy.
- A compiled theme and a runtime theme cannot differ, because one resolver handles both, at build time and on the
  device.
- A theme from an unknown author is safe to load, and it cannot break focus, accessibility or the ad band.
- An author controls icons, type and motion without writing code, and Lux's own themes prove the primitives
  because they have nothing else to use.
- A person can see who published a theme, every signed version is publicly logged, and Lux has no signing key to
  lose.
- One precedence order covers defaults, themes, apps and users.
- The website's theme switcher chooses among compiled themes, and the playground's preview is the runtime path.

**Negative / costs**
- Every renderer changes from generated constants to a resolved table, and the desktop renderer draws its icon
  atlas at run time with strokes, gradients and clips.
- Each renderer implements twelve animation properties, and their results must be compared at fixed times in
  screenshot tests, because four animation engines are involved.
- Umbra gains modules that parse untrusted input: the theme itself, and from Lux 1.0 certificates, log proofs and
  timestamp tokens. Each has a fuzz target, and the WebAssembly build grows by their size.
- Native builds gain the OpenType Sanitizer with its decoders, and `lux-theme` gains the HarfBuzz subsetter.
- On the web a runtime theme's bundled font is not used, and its text takes the page's font, until the
  sanitiser is measured in the WebAssembly build and turned on there. Embedded themes keep their fonts.
- Lux owns a theme format, its validator, a trust snapshot, a revocation list and their compatibility promise.
- Trust rests on GitHub's identity tokens and on the public Sigstore instance. If either is unavailable, nothing
  new can be signed, while everything already signed still verifies.
- Layout is limited to rows of known items. A design that needs free positioning needs a change to the contract.
- The Picture in Picture window, the AirPlay route list and Safari's native video mode stay unthemed.
- A theme below the level AA contrast minimums is rejected, which is stricter than styling a web player freely.

**Budgets to confirm in the implementation**
- Activating an embedded theme: 4 ms on the desktop reference machine and one 60 Hz frame under the low-memory
  profile, including the desktop icon atlas.
- A theme bundle of today's size is 54 kB, or 6 kB compressed, without fonts; the resolver must fit the
  WebAssembly size limits already enforced in CI. The size of the signature verifier is not known yet, and
  neither is the size the OpenType Sanitizer adds to the WebAssembly build, which decides whether
  `LUX_THEME_FONTS` can be on by default there.
- The web cost of applying a theme measured 0.6 ms to 1.0 ms for 400 properties. The C++ costs are not measured
  yet.
- Animation: no measurable change of the frame interval on each platform's reference device, and at most 0.5 ms
  of processor time a frame on desktop. Only one Mac has been measured.

**Follow-ups**, filed at priority p1 after this ADR merges, ahead of the remaining M11 work:
- Define the theme contract: split `design/` into contract and values, rename `theme` to `scheme`, add
  `themeable` to the settings schema and the theme layer to the registry, and give each contrast pair its role.
- Build `umbra::theme` (unpack, validate, resolve, diagnostics) with the JSON parser in `umbra/base`, the SVG
  subset reader, the conformance corpus and the fuzz targets, and the `lux-theme` tool.
- Move the current look into `themes/` as the first official theme, with no visual change, add
  `themes/index.json`, and wire `LUX_THEMES` into the build and the bundles into the release assets.
- Publish the layout in the ViewModel and derive the focus graph from it; implement proximity wake, the time
  toggle and idle states in `umbra::ui`.
- Project the resolved theme over the C ABI, then one issue for each renderer: web, desktop, SwiftUI and Compose.
- Animations: the slots in `umbra::ui`, the resolved form in `umbra::theme`, then playback in each renderer with
  device measurements.
- Fonts: the font order and tabular timecodes in each renderer, the OpenType Sanitizer behind
  `LUX_THEME_FONTS` with its size measured in the WebAssembly build, and subsetting in `lux-theme pack`.
- Runtime registration and live switching, with the Apple full-screen behaviours above verified on devices.
- Signing: verification primitives in `CryptoProvider`, the verifier and trust snapshot, the release workflow's
  signing step and revocation list, and the `lux-theme-template` repository. These are scheduled for Lux 1.0.
- The playground exports a theme folder, and the website's theme switcher uses runtime registration.
- Later and not p1: the Lottie converter, the theme gallery, and the ML-DSA signature with the ADR that settles
  its key.

## Pros and cons of the options

### A — In each SDK

- Good, because each platform already parses JSON.
- Bad, because four validators and four resolvers must agree on acceptance, alias resolution and gamut mapping,
  and nothing forces them to.
- Bad, because desktop still needs a C++ loader, so the shared implementation exists anyway.

### B — At build time only

- Good, because start-up does no work and every reference is checked by a compiler.
- Bad, because a runtime theme is impossible, which rules out the website's switcher and third-party themes.
- Bad, because generated code for five languages is five places for a theme to behave differently.

### C — Once, in Umbra

- Good, because acceptance and resolution are the same everywhere by construction.
- Good, because one module is fuzzed and reviewed as the trust boundary.
- Bad, because the resolver runs at every start-up, even for embedded themes, and adds to the WebAssembly size.

### L1 — Fixed named layouts

- Good, because every layout is designed and tested by Lux.
- Bad, because a new arrangement needs a player release, and a hybrid layout is a new built-in each time.
- Bad, because a built-in layout is a built-in look.

### L2 — Rows of known items

- Good, because all four prototype layouts are data, and each maps onto every platform's linear layout.
- Good, because the focus graph can be derived and checked.
- Bad, because free positioning and overlapping are out of reach.

### L3 — Markup or platform views

- Good, because anything can be built.
- Bad, because a theme becomes code for one platform, cannot be validated, and can break focus and
  accessibility.

### S1 — A digest only

- Good, because it needs no verifier and no trust material.
- Bad, because a person cannot tell an official theme from a copy, and nothing stops an old version being served
  as the current one.

### S2 — Keys that Lux and each author hold

- Good, because verification is two signature checks with no certificates, logs or timestamps, and a hybrid
  with ML-DSA is post-quantum from the first day.
- Bad, because Lux must keep a private key for years, offline or in a hardware module, and a leaked key forges
  the official badge until every player learns a new one.
- Bad, because each author needs a key of their own and a way to publish, rotate and revoke it, which is a
  registry that Lux would have to run.
- Bad, because nothing records what was signed, so a misused key leaves no public trace.

### S3 — Sigstore keyless signing

- Good, because there is no long-lived private key: the release workflow's identity is the credential.
- Good, because every signature is in a public log, and an author needs only a GitHub repository.
- Good, because the bundle carries its proofs, so verification works offline.
- Bad, because the verifier must read certificates, log proofs and timestamp tokens, which is more code to fuzz
  than two signature checks, and no C++ client exists to reuse.
- Bad, because it is not post-quantum. That waits for a second, ML-DSA signature on official themes, which
  brings back one long-lived key, and for Sigstore's own post-quantum service on community themes.
- Bad, because signing depends on two outside services, and signing on one's own machine publishes an email
  address.

## References

- [Issue #1660](https://github.com/LuisAhumadaMartens/Lux/issues/1660)
- [Theming, video sizing and filters](../research/theming-sizing-and-filters.md)
- [Theme contract, schema and examples](../../design/contract/README.md)
- [Animating a theme](../guides/animating-a-theme.md)
- [Signing a theme](../guides/signing-a-theme.md)
- [DTCG: Design Tokens Format Module 2025.10](https://www.designtokens.org/tr/2025.10/format/)
- [DTCG: Design Tokens Color Module 2025.10](https://www.designtokens.org/tr/2025.10/color/)
- [DTCG: Design Tokens Resolver Module 2025.10](https://www.designtokens.org/tr/2025.10/resolver/)
- [CSS Color Module Level 4: OKLCH](https://www.w3.org/TR/css-color-4/#ok-lab)
- [WCAG 2.2: contrast (minimum)](https://www.w3.org/TR/WCAG22/#contrast-minimum)
- [WCAG 2.2: non-text contrast](https://www.w3.org/TR/WCAG22/#non-text-contrast)
- [WCAG 2.2: three flashes or below threshold](https://www.w3.org/TR/WCAG22/#three-flashes-or-below-threshold)
- [Web Animations](https://www.w3.org/TR/web-animations-1/)
- [OpenType Sanitizer](https://github.com/khaledhosny/ots)
- [HarfBuzz: `hb-subset`](https://harfbuzz.github.io/harfbuzz-hb-subset.html)
- [SIL Open Font License: questions and answers](https://openfontlicense.org/ofl-faq/)
- [Semantic Versioning 2.0.0](https://semver.org/spec/v2.0.0.html)
- [RFC 8785: JSON Canonicalization Scheme](https://www.rfc-editor.org/rfc/rfc8785)
- [RFC 3161: Time-Stamp Protocol](https://www.rfc-editor.org/rfc/rfc3161)
- [Sigstore: bundle format](https://github.com/sigstore/protobuf-specs/blob/main/protos/sigstore_bundle.proto)
- [Sigstore: client specification](https://github.com/sigstore/architecture-docs/blob/main/client-spec.md)
- [Fulcio: certificate extensions](https://github.com/sigstore/fulcio/blob/main/docs/oid-info.md)
- [Fulcio: identity tokens](https://github.com/sigstore/fulcio/blob/main/docs/oidc.md)
- [Sigstore: Rekor v2](https://blog.sigstore.dev/rekor-v2-ga/)
- [Sigstore: post-quantum plan](https://blog.sigstore.dev/pqc-sigstore/)
- [Sigstore: trust root](https://github.com/sigstore/root-signing)
- [Content Security Policy Level 3](https://www.w3.org/TR/CSP3/)
- [Constructable style sheets](https://drafts.csswg.org/cssom/#extensions-to-the-document-or-shadow-root-interface)
- [App Review Guidelines, 2.5.2](https://developer.apple.com/app-store/review/guidelines/#software-requirements)
- [Apple: `AVPictureInPictureController.ContentSource`](https://developer.apple.com/documentation/avkit/avpictureinpicturecontroller/contentsource)
- [Apple: `preferredScreenEdgesDeferringSystemGestures`](https://developer.apple.com/documentation/uikit/uiviewcontroller/preferredscreenedgesdeferringsystemgestures)
- [Lux ADR-0007: UI architecture](0007-ui-architecture.md)
- [Lux ADR-0014: Dependency and licensing policy](0014-dependency-and-licensing-policy.md)
- [Lux ADR-0017: Settings schema](0017-settings-schema-and-configuration.md)
- [Lux ADR-0019: Design tokens](0019-design-tokens.md)
- [Lux ADR-0028: Headless UI state machine](0028-headless-ui-state-machine.md)
- [Lux ADR-0040: Fullscreen and picture-in-picture](0040-fullscreen-and-picture-in-picture.md)
