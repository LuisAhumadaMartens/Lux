# 0068 — Author token colours in OKLCH and map gamuts in the generator

- **Status:** Accepted
- **Date:** 2026-12-20
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #1662

## Context

[ADR-0019](0019-design-tokens.md) lets a token colour be authored in sRGB, Display P3 or Rec. 2020, and all 18
literal colours in `design/tokens/` were sRGB triplets. RGB coordinates say little about how a colour looks: two
steps of a palette cannot be compared by reading them, and making a colour more vivid means changing its colour
space. OKLCH separates lightness, chroma and hue, is perceptually even enough to build palettes by hand, and is
not tied to a gamut, so one notation covers sRGB and wide-gamut colours. The DTCG Color module 2025.10 defines it
as `"colorSpace": "oklch"`, and every current browser engine accepts `oklch()`.

The maintainer decided on 2026-12-20 that Lux supports OKLCH everywhere and that it is the default authoring space
for tokens and themes. Two things were left to settle. SwiftUI, Compose and the C++ renderers have no OKLCH colour
type, so something has to turn an OKLCH colour into values they can draw. And an OKLCH colour may lie outside the
gamut of the display it is shown on, so something has to decide what that display shows.

## Decision drivers

- One notation for every colour, readable by a person, with sRGB, Display P3 and Rec. 2020 still accepted.
- Every platform shows the same colour for the same token on the same class of display.
- The contrast evidence must cover each value a display can actually show.
- Semantic and component tokens are public API: no change to the generated colour types or to token names.
- No new dependency; the generator stays on the Python standard library ([ADR-0017](0017-settings-schema-and-configuration.md)).

## Considered options

1. **A — Resolve OKLCH in the generator.** The source is OKLCH. The generator converts and gamut-maps each colour
   once and writes values every platform can draw; the web output also carries the native `oklch()` form.
2. **B — Carry OKLCH to every platform.** The generated colour type gains an OKLCH colour space, each renderer
   converts at run time, and the web declares `oklch()` behind `@supports` alone and leaves mapping to the browser.
3. **C — Keep RGB sources and accept OKLCH only at the edges.** The playground and documentation speak OKLCH and
   convert to sRGB or Display P3 before anything is written to `design/tokens/`.

## Decision

Chosen option: **A.** The generator already owns the sRGB fallback of every wide-gamut colour, with the CSS Color 4
gamut-mapping algorithm and a contrast check on the result. Extending that one implementation is the only option in
which the mapping exists once, is tested once and is covered by the contrast evidence.

### Authoring

- OKLCH is the default authoring space. Every literal colour in `design/tokens/` is written as
  `"colorSpace": "oklch"` with `components` `[L, C, H]`: lightness from 0 to 1, chroma from 0 to 1, and hue in
  degrees from 0 up to, but not including, 360. Lux bounds chroma before conversion to keep calculations finite.
- sRGB, Display P3 and Rec. 2020 remain accepted inputs and keep the values ADR-0019 gave them. The other DTCG
  colour spaces stay rejected.
- Rec. 2020 components are encoded with the reference transfer function of ITU-R BT.2020, the piecewise curve with
  an exponent of 0.45 that the generator has always used and that the DTCG Color module cites for this space. The
  typed outputs carry those components unchanged, and the sRGB fallback of an existing Rec. 2020 colour does not move.
- Components are numbers. The DTCG `none` keyword is rejected; an achromatic colour is written with chroma 0 and
  hue 0.
- A lightness of 0 is black and a lightness of 1 is white, whatever chroma and hue are written beside it. Every
  output treats such a colour as if its chroma and hue were 0.
- `hex` stays optional. When present it must equal the generated sRGB fallback rounded to 8 bits per channel, and
  the validator rejects a token where it does not, so the fallback a design tool reads cannot drift from the colour.
- By convention lightness and chroma are written to four decimal places and hue to two. That is enough to
  reproduce any 8-bit sRGB colour exactly.

### Conversion and gamut mapping

- The generator converts OKLCH through Oklab and CIE XYZ (D65) with the matrices of CSS Color 4.
- A colour outside a destination gamut is mapped with the CSS Color 4 algorithm for an RGB destination: a binary
  search that reduces OKLCH chroma and returns the clipped colour once it is within one just-noticeable difference
  (ΔEOK 0.02) of the reduced one. A lightness of 1 or more maps to white and of 0 or less to black.
- The generator maps to sRGB, Display P3 and Rec. 2020. sRGB and Display P3 results are rounded to five decimal
  places. A Rec. 2020 result is only ever written as OKLCH, with lightness and chroma rounded to six decimal places
  and hue to three, so no output depends on how a Rec. 2020 triplet is encoded. Alpha is never mapped.

### Typed outputs: TypeScript, Swift, Kotlin and C++

- The generated colour type is unchanged. It keeps its three colour spaces and its sRGB fallback, so no renderer and
  no integrator sees a new case.
- An OKLCH colour inside sRGB is emitted as an sRGB colour.
- An OKLCH colour outside sRGB is emitted as a Display P3 colour. Its components are the exact conversion when the
  colour lies inside Display P3 and the gamut-mapped value otherwise, and it carries the gamut-mapped sRGB fallback.
- An OKLCH colour therefore never produces Rec. 2020 in these outputs. A token that must exceed Display P3 on a
  native renderer is authored in Rec. 2020.

### Web output

The rule is that the generator does the mapping and the browser is not asked to. A browser's own treatment of a
colour its display cannot show is outside Lux's control and outside the contrast check, so the stylesheet offers
native `oklch()` only to a display class whose gamut holds the colour.

The stylesheet never uses `color(rec2020 …)`. CSS Color 4 has changed the transfer function of that syntax from
the BT.2020 reference curve to a power of 2.4, and browsers are part-way through following it: the Chromium 159
and WebKit 27.2 builds measured for this ADR still draw `color(rec2020 0.5 0.5 0.5)` as `#8b8b8b`, where the
specification now gives `#787878`. One triplet therefore names two colours, depending on the browser, and the
contrast check can vouch for only one of them. `oklch()` has a single meaning and reaches every colour a Rec. 2020
display can show. A browser without it keeps the Display P3 or sRGB declaration.

Each OKLCH colour is declared in this order:

1. Its sRGB fallback as `rgb()`, unconditionally.
2. If it lies inside sRGB: the authored `oklch()` inside `@supports (color: oklch(0 0 0))`.
3. If it lies inside Display P3 but outside sRGB: the authored `oklch()` inside `@media (color-gamut: p3)` and the
   same `@supports` check.
4. If it lies outside Display P3: the gamut-mapped `color(display-p3 …)` inside `@media (color-gamut: p3)` and an
   `@supports` check for that syntax, followed by an `oklch()` declaration inside `@media (color-gamut: rec2020)`
   and the `oklch()` check. That declaration is the authored colour when Rec. 2020 holds it and the colour mapped
   into Rec. 2020 otherwise.

A colour with a lightness of 0 or 1 lies inside sRGB and is declared as `oklch(0% 0 0)` or `oklch(100% 0 0)`.
Browsers do not treat a chromatic endpoint as black or white: the same two builds draw `oklch(100% 0.25 30)` as
`rgb(255 177 147)`.

A colour authored in Display P3 keeps ADR-0019's `color(display-p3 …)` declaration. A colour authored in Rec. 2020
is converted to OKLCH and declared as `oklch()` inside `@media (color-gamut: rec2020)` and the `oklch()` check; a
Display P3 display keeps its sRGB fallback, as before.

Lightness is written as a percentage, as in `oklch(68.48% 0.1479 237.32)`. A token whose value holds several
literal colours, such as a shadow, upgrades them together when the browser supports every colour syntax in the
declaration. Each referenced colour or shadow follows the cascade of its own custom property. For example, a
referenced colour can take its Display P3 value while a literal in the same shadow keeps its sRGB fallback.

### Contrast

The validator checks each pair using the authored colours, the generated native values for Display P3 and Rec. 2020, and the
web declarations for all three display classes. For each display it checks the combinations of supported colour
syntaxes, since one token may fall back while the other uses a wider gamut. The lowest ratio must meet the threshold. Colours are composited
source-over in sRGB encoding before the WCAG relative luminance is taken.

### Playground and runtime themes

- The playground shows the shipped colours as `oklch()`, accepts `oklch()` as well as hexadecimal input, and
  exports an OKLCH edit as a DTCG OKLCH colour without a `hex` member.
- The playground labels each ratio as an sRGB preview estimate and shows whether it meets the pair’s threshold in that preview. The token validator
  determines whether an export meets the minimum across all gamuts and Resolver contexts.
- The runtime token-map API keeps taking the generated colour type. Whether a theme file may carry OKLCH to a
  loader that converts it at run time belongs to the theme architecture (#1660). If it may, that loader must
  reproduce this generator's values and prove it against vectors generated from it.

### What this supersedes

This ADR supersedes the authoring rule and the web rule in ADR-0019's *Wide gamut* paragraph: OKLCH joins the
accepted colour spaces as the default, the web output gains the declarations above, and a colour authored in
Rec. 2020 reaches the web as `oklch()` instead of `color(rec2020 …)`. The rest of ADR-0019 stands, including the
sRGB fallback for every colour outside sRGB, the values and typed outputs of colours authored in Display P3 or
Rec. 2020, the HDR tokens, and the requirement that contrast is checked on generated fallbacks as well as on
authored colours.

## Consequences

**Positive**
- Palettes are authored and reviewed in lightness, chroma and hue, and a colour becomes wide-gamut by raising its
  chroma, with no change of colour space.
- Every platform draws values produced by one implementation, and the contrast evidence covers each of them.
- No public type, token name or dependency changes.
- The `hex` member is checked, so it cannot disagree with the colour.

**Negative / costs**
- Lux owns the OKLCH conversion and the gamut mapping, and must follow CSS Color 4 if either changes.
- The converted primitives round to the same 8-bit sRGB values as before, but their generated floating-point
  components moved by up to 0.0005.
- The stylesheet gains one declaration for each literal colour, 18 today.
- A browser that supports `color()` but not `oklch()` shows the sRGB fallback for a colour inside Display P3, and
  the Display P3 value at most on a Rec. 2020 display.
- OKLCH colours stop at Display P3 on native renderers.
- Rec. 2020 components keep the BT.2020 reference curve while CSS moves to a power of 2.4. A renderer that draws
  the typed Rec. 2020 form must decode it with the reference curve, and a design tool that exports Rec. 2020 with
  the newer curve would need its values converted. No shipped token is authored in Rec. 2020.

**Follow-ups**
- #1660 decides whether theme files carry OKLCH to a run-time loader, under the constraint above.
- D-19 (#19) and M11 map the Display P3 values onto each renderer's compositing, as ADR-0019 already requires.
- If the DTCG Color module adopts the 2.4 curve for Rec. 2020, a new ADR decides whether authored values follow it.

## Pros and cons of the options

### A — Resolve OKLCH in the generator
- Good, because one tested implementation produces every value and the contrast check sees all of them.
- Good, because the generated types and the public token API do not change.
- Bad, because native renderers cannot show an OKLCH colour beyond Display P3.

### B — Carry OKLCH to every platform
- Good, because a renderer could map to the exact gamut of its display.
- Bad, because the conversion and the mapping would exist in TypeScript, Swift, Kotlin and C++ and could disagree.
- Bad, because the generated colour type gains a case that every integrator's code must handle.
- Bad, because on the web the colour shown on an sRGB display would be whatever the browser makes of it, which the
  contrast check never sees.

### C — Keep RGB sources and accept OKLCH only at the edges
- Good, because the generator does not change.
- Bad, because the source would no longer record the colour that was chosen, and it contradicts the decision that
  OKLCH is the default authoring space.

## References

- [Issue #1662](https://github.com/LuisAhumadaMartens/lux/issues/1662)
- [DTCG: Design Tokens Color Module 2025.10](https://www.designtokens.org/tr/2025.10/color/)
- [CSS Color Module Level 4: Oklab and OKLCH](https://www.w3.org/TR/css-color-4/#ok-lab)
- [CSS Color Module Level 4: gamut mapping](https://www.w3.org/TR/css-color-4/#gamut-mapping)
- [CSS Color Module Level 4: sample code for colour conversions](https://www.w3.org/TR/css-color-4/#color-conversion-code)
- [CSS Working Group issue 12574: define the Rec. 2020 colour space to use a 2.4 gamma](https://github.com/w3c/csswg-drafts/issues/12574)
- [DTCG: Design Tokens Color Module 2025.10, Rec. 2020](https://www.designtokens.org/tr/2025.10/color/#rec-2020)
- [Media Queries Level 5: `color-gamut`](https://www.w3.org/TR/mediaqueries-5/#color-gamut)
- [Lux ADR-0019: design tokens](0019-design-tokens.md)
- [Lux ADR-0017: settings schema and configuration](0017-settings-schema-and-configuration.md)
