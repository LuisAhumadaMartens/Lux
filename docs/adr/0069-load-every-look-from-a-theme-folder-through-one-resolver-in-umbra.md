# 0069 — Load every look from a theme folder through one resolver in Umbra

- **Status:** Accepted
- **Date:** 2026-12-20
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #1660

## Context

[ADR-0007](0007-ui-architecture.md) splits the interface into tokens for appearance, the headless `umbra::ui` for
behaviour and a thin renderer per platform. [ADR-0019](0019-design-tokens.md) generates the tokens from DTCG
sources into CSS, TypeScript, Swift, Kotlin and C++, and sketches runtime themes as a token map that each SDK
loads with its platform's JSON support. Three things have changed since.

- **The look is more than tokens.** The maintainer's prototype varies the layout (one inline row, two rows, a
  scrubber flush with the bottom edge, hybrids), the track and its surfaces (an invisible resting line, proximity
  wake, a buffer bar, a glass dock, chapter segments), the time display and several behaviour parameters. Today
  each renderer hard-codes one arrangement: `ComputeLayout` on desktop, a style sheet on the web.
- **The maintainer ruled out a built-in look** (#1660, 2026-12-20). Player code contains no look. Every look,
  including the default, comes from a theme in one on-disk format, a folder or a bundle. Releases bundle every
  official theme. If any part is compiled, the build takes one or more theme folders as input and fails without
  one, and a theme behaves identically whether it was compiled in or loaded at run time. Themed controls stay in
  full screen on iOS, iPadOS and tvOS. The website will later switch the demo player between themes live.
- **Colours are authored in OKLCH** (ADR-0068, in review as #1682). That ADR leaves OKLCH in run-time theme files
  to this one.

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
  accessibility, or exhaust memory.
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

## Decision

Chosen options: **C and L2.** A theme is a folder in one format. A new Umbra module, `umbra::theme`, is the only
code that validates and resolves it. A build embeds validated folders; an app registers more at run time; both
take the same path through the resolver. A theme arranges a fixed vocabulary of items into rows and sets
themeable settings, and nothing in it is executable.

### Vocabulary

- A **theme** is a complete look: a folder in the format below.
- ADR-0019's `theme` modifier, with the contexts `dark` and `light`, is renamed **`scheme`**. A theme provides
  one or both schemes. The old modifier name stays as an alias for one minor release, the grace period ADR-0019
  gives a renamed token.
- The **theme contract** is everything a theme may refer to: token names and types, icon names, control
  identifiers, layout items, filter operations and themeable settings. It has one integer version.

### The theme folder

```text
<theme-id>/
  theme.json              manifest: identity, options, layouts, surfaces, filters, settings
  tokens/
    base.tokens.json      DTCG 2025.10 tokens: a value for every semantic token
    <modifier>-<context>.tokens.json
  icons/<icon-name>.svg   one file for every icon name in the contract
  decorations/<name>.svg  optional
  preview.svg             what a theme switcher shows
  LICENCE
```

- `theme.json` follows the [draft schema](../research/theme-format-draft/theme.schema.json). It names the theme
  (`id` in reverse-DNS form, `name`, `version`), the contract version it was written for, its schemes, its token
  files for the base and for each context of `scheme`, `contrast`, `density`, `motion` and `dynamic-range`, its
  icons, and the sections described below.
- Token files stay pure DTCG, so DTCG tools read them. Colours are DTCG Color-module values and are authored in
  OKLCH: `{"colorSpace": "oklch", "components": [0.662, 0.187, 249.8]}` is the blue the maintainer chose for the
  classic two-row look. sRGB and Display P3 are accepted as inputs. A theme may define private primitives; it
  must give every semantic token a value and may override component tokens.
- The contract, not a theme, owns token names, types, descriptions, stability levels, the ranges of dimension
  tokens such as `target.minimum` for each density, the contrast pairs of #58 and the default aliases from
  component tokens to semantic tokens. `design/tokens/` becomes that contract, and its values move into the
  official theme folders under `design/themes/`.
- A theme folder contains no script, no markup, no shader, no font, no raster image and no address. Paths in the
  manifest are relative, lower-case and cannot leave the folder.
- A **bundle** is the same folder as one canonical JSON document: every file under its relative path, with keys
  sorted and insignificant white space removed. It is what an app downloads and what a build embeds, and its
  SHA-256 digest identifies the theme's exact content.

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
[example manifests](../research/theme-format-draft/README.md) show each one.

Rows with one growing item map directly onto a flex row on the web, a horizontal stack in SwiftUI, a `Row` in
Compose and the desktop renderer's existing row packing, so no renderer needs a constraint solver.

`umbra::ui` consumes the layout, not only the renderers. It publishes the regions, rows and items in the
ViewModel and derives the focus graph from row order and item order, so a renderer never reports geometry for
focus and a theme cannot produce an unreachable control. The ad band of
[ADR-0042](0042-keep-player-chrome-off-the-ad-and-reduce-it-to-an-ad-band.md) is not a layout: a theme styles it
through tokens, and its structure and geometry stay fixed.

The `ui.layout.*` keys choose a layout by name for each class, and an empty value selects the theme's first
layout that serves the class. A theme need not serve every class. One that has no layout for the active class is
rejected on that device with a structured error. There is no fallback from `tv` to `desktop`, because the target
sizes and the focus order differ. Official themes serve all three.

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

**Options** let an app choose among variations a theme offers. A theme declares each option it reads, with its
allowed values and a default, and attaches token files or settings to values. The app supplies values through
`ui.theme.options`, a string list of `name=value` entries. A value for an option the active theme does not declare
is kept and has no effect, like a setting on a platform where it does nothing, so an app can switch themes
without clearing its options.

### One resolver

`umbra::theme` does four things, on every platform and at build time:

1. **Unpack** a bundle or read a folder, within limits: 1 MiB in total, 512 files, JSON nesting of 32, 4096
   tokens, alias chains of 16 and no cycles, 4096 path commands in an icon.
2. **Validate** against the contract: the manifest, the token types and ranges, that every semantic token, every
   icon and every `required` setting is present, that each layout places `progress` at most once and every slot
   exactly once, that every name a section refers to exists, and that the declared contrast pairs meet #58's
   thresholds in every scheme and contrast context after gamut mapping. A theme that fails is rejected whole,
   with the failing path and rule; nothing is applied in part and nothing is clamped.
3. **Resolve** for the active contexts and options: aliases, then OKLCH to sRGB and Display P3 with ADR-0068's
   mapping, so no output colour is one the contrast check did not see.
4. **Publish** an immutable resolved theme. `umbra::ui` takes the layout and the theme's settings layer. The
   renderers receive tokens, icon paths, surfaces and filter stacks as versioned sections beside the ViewModel
   over the C ABI of [ADR-0051](0051-drive-the-headless-ui-from-one-shared-driver-and-project-it-over-the-c-abi.md).

Compiling does steps 1 and 2 and stops. A build embeds the validated bundle, and the player resolves it at load
with the same code that resolves a runtime theme, on the same device. Identical behaviour is therefore a property
of the design, not of two implementations agreeing: there is no generated per-platform theme code to drift.
What compiling buys is that an invalid theme fails the build, the player does no validation or file access for
embedded themes at start-up, and the release contains exactly the themes it was built with.

- The build takes `LUX_THEMES`, a list of theme folders. Configuration fails if a target that contains a renderer
  is built with an empty list. The first folder is the build's default theme, which `ui.theme.id` selects when it
  is empty. The repository's presets pass every folder under `design/themes/`, so releases bundle every official
  theme.
- The bundles of official themes are committed and checked for drift, as generated settings and tokens are, so
  an ordinary build needs no tool. A build given another folder runs `lux-theme`, a command-line tool built from
  `umbra::theme`; a cross-compiling build points `LUX_THEME_TOOL` at a host copy, which releases publish.
  `lux-theme check` and `lux-theme pack` are also what a theme author runs.
- At run time an app registers a bundle with a player's UI module and may pass the digest it expects. Selecting
  it is a `live` change of `ui.theme.id`: the resolved theme is swapped between two frame-coalesced snapshots
  (ADR-0028), and the pipeline is not touched, so playback continues. Attaching a UI with no theme available is
  a structured error; a player without a UI needs no theme.
- The JSON parser is Lux's own. The one inside `umbra/fetch/content_steering.cc` moves to `umbra/base` with depth
  and size limits, which also ends ADR-0019's wait for a JSON library. The SVG subset gets a small reader of its
  own that shares `umbra/base`'s character-reference decoding, as the TTML and MPD parsers do. The
  unpacker, the SVG reader and the resolver each get a fuzz target.

### Renderers

- Renderers keep typed access. The generators emit identifiers for tokens, icons and controls from the contract,
  and stop emitting values. A renderer asks the resolved theme for the value of an identifier.
- **Web.** The resolved tokens become the existing `--lux-*` custom properties in one constructed style sheet on
  the shadow root, and icons are built as SVG elements through the document API. Both work under
  `style-src 'self'` and `img-src 'self'`, as measured in the research note, so a runtime theme needs no change
  to a page's content security policy and no `innerHTML`. Page styles on the host element still outrank the
  theme, which is the integrator layer in CSS form.
- **Desktop.** The renderer builds its signed-distance-field atlas from the theme's icon paths when a theme is
  activated, instead of embedding one atlas. The path reader must accept curves, which today's icon generator
  rejects.
- **SwiftUI and Compose** draw icon paths with their native path types and read tokens from the resolved theme.

### Assets

- Icons and decorations are static SVG in a strict subset: `svg` with a `viewBox`, `g`, `path` and the basic
  shapes, filled, with `fill-rule`. An icon takes the colour of its control; a decoration path may name one
  colour token. Strokes, text, images, gradients, filters, styles, scripts, animation, links and external
  references are rejected. `lux-theme pack` normalises shapes to absolute path commands.
- There is no raster asset of any kind and no vector animation runtime. State changes use motion tokens and
  two-state icons.
- A theme carries no font files, because a font is a binary parsed by FreeType and the platform text stacks and
  carries its own licence. Typography tokens choose among platform font stacks and fonts the app registered.

### Versioning, integrity and trust

- `format` is the major version of the folder layout; a player rejects a format it does not know.
- `requires.contract` is the contract version a theme was written for. The contract only grows within a major
  Lux release: new tokens come with a contract default alias, new controls land in the `rest` slot, new icons
  fall back to the contract's named substitute, and new `required` settings are not added. A renamed token keeps
  its alias for a minor release, as ADR-0019 already requires. A theme written for contract *n* therefore loads
  on every later player of the same major release, and a theme that needs a newer contract than the player has
  is rejected.
- Themes are not signed in this format. Validation is what makes a theme safe, whoever wrote it, because it is
  bounded data that cannot execute or fetch. Integrity is the bundle's SHA-256 digest, which an app may pin when
  it registers a theme and which release attestation covers for official themes. Authenticity of a downloaded
  theme is the app's transport. A signature scheme can be added to the bundle later through the crypto provider
  without changing the folder.
- Store rules: a theme is data, not code, so downloading one does not fall under the rules against downloaded
  code. The research note records the reasoning and its limit.

### Full screen on Apple platforms

Themed controls are Lux's own views drawn by the SwiftUI renderer from the resolved theme, in every presentation
mode. `AVPlayerViewController` is never used, so there are no system controls to fall back to.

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
- **AirPlay.** The route button is a themed Lux control placed over the system route picker, whose list is
  system UI. During AirPlay video through the `AVPlayer` capability of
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
  theme through generated identifiers.
- ADR-0068's choice of the generator as the place where gamut mapping runs, once that ADR merges: the algorithm
  and the rule stay, and the mapping also runs in the resolver. The generator keeps its copy only until token
  values leave the generated outputs.

## Consequences

**Positive**
- Player code holds no look, and the default look is a folder anyone can read and copy.
- A compiled theme and a runtime theme cannot differ, because one resolver handles both on the device.
- A theme from an unknown author is safe to load, and it cannot break focus, accessibility or the ad band.
- One precedence order covers defaults, themes, apps and users.
- The website's theme switcher and the playground's preview are the ordinary runtime path.

**Negative / costs**
- Every renderer changes from generated constants to a resolved table, and the desktop renderer builds its icon
  atlas at run time.
- Umbra gains a module that parses untrusted input, with three fuzz targets, and the WebAssembly build grows by
  its size.
- Lux owns a theme format, its validator and its compatibility promise.
- Layout is limited to rows of known items. A design that needs free positioning needs a change to the contract.
- The Picture in Picture window, the AirPlay route list and Safari's native video mode stay unthemed.
- Rejecting a theme for contrast makes theme writing stricter than styling a web player.

**Budgets to confirm in the implementation**
- Activating an embedded theme: 4 ms on the desktop reference machine and one 60 Hz frame under the low-memory
  profile, including the desktop icon atlas.
- A theme bundle of today's size is 54 kB, or 6 kB compressed; the resolver must fit the WebAssembly size limits
  already enforced in CI.
- The web cost of applying a theme measured 0.6 ms to 1.0 ms for 400 properties. The C++ costs are not measured
  yet.

**Follow-ups**, filed with milestone M11 after this ADR merges:
- Define the theme contract: split `design/tokens/` into contract and values, rename `theme` to `scheme`, add
  `themeable` to the settings schema and the theme layer to the registry.
- Build `umbra::theme` (unpack, validate, resolve) with the JSON parser in `umbra/base`, the SVG subset reader,
  the conformance corpus and the fuzz targets, and the `lux-theme` tool.
- Move the current look into `design/themes/` as the first official theme, with no visual change, and wire
  `LUX_THEMES` into the build.
- Publish the layout in the ViewModel and derive the focus graph from it; implement proximity wake, the time
  toggle and idle states in `umbra::ui`.
- Project the resolved theme over the C ABI, then one issue for each renderer: web, desktop, SwiftUI and Compose.
- Runtime registration and live switching, with the Apple full-screen behaviours above verified on devices.
- The playground exports a theme folder, and the website's theme switcher uses runtime registration.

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

## References

- [Issue #1660](https://github.com/LuisAhumadaMartens/lux/issues/1660)
- [Theming, video sizing and filters](../research/theming-sizing-and-filters.md)
- [Draft theme schema and examples](../research/theme-format-draft/README.md)
- [DTCG: Design Tokens Format Module 2025.10](https://www.designtokens.org/tr/2025.10/format/)
- [DTCG: Design Tokens Color Module 2025.10](https://www.designtokens.org/tr/2025.10/color/)
- [DTCG: Design Tokens Resolver Module 2025.10](https://www.designtokens.org/tr/2025.10/resolver/)
- [CSS Color Module Level 4: OKLCH](https://www.w3.org/TR/css-color-4/#ok-lab)
- [Content Security Policy Level 3](https://www.w3.org/TR/CSP3/)
- [Constructable style sheets](https://drafts.csswg.org/cssom/#extensions-to-the-document-or-shadow-root-interface)
- [App Review Guidelines, 2.5.2](https://developer.apple.com/app-store/review/guidelines/#software-requirements)
- [Apple: `AVPictureInPictureController.ContentSource`](https://developer.apple.com/documentation/avkit/avpictureinpicturecontroller/contentsource)
- [Apple: `preferredScreenEdgesDeferringSystemGestures`](https://developer.apple.com/documentation/uikit/uiviewcontroller/preferredscreenedgesdeferringsystemgestures)
- [Lux ADR-0007: UI architecture](0007-ui-architecture.md)
- [Lux ADR-0017: Settings schema](0017-settings-schema-and-configuration.md)
- [Lux ADR-0019: Design tokens](0019-design-tokens.md)
- [Lux ADR-0028: Headless UI state machine](0028-headless-ui-state-machine.md)
- [Lux ADR-0040: Fullscreen and picture-in-picture](0040-fullscreen-and-picture-in-picture.md)
