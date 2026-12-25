# 0083 — Register native effects as one-pass descriptions, and choose the fallback in the renderer

- **Status:** Accepted
- **Date:** 2026-12-25
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #1747

## Context

[ADR-0070](0070-size-the-player-from-a-preferred-aspect-ratio-and-fill-the-frame-through-bounded-filter-stacks.md)
lets a theme name a registered effect, `{"op": "effect", "name": ..., "parameters": {...}, "fallback": [...]}`,
and leaves the registration interface as a follow-up. The theme side exists: Umbra validates the name, the
parameters and the fallback, and the resolved stack carries the effect beside its fallback operations.

Nothing reads the effect. The desktop presenter receives only the built-in operations through
`penumbra::VideoFilterStack`, so it cannot tell that a theme asked for an effect. The web element receives the
effect in the theme projection and ignores it. No renderer has a way for an application to supply the code.

## Decision drivers

- A theme stays data. Effect code comes from the application, at build time on desktop
  ([ADR-0030](0030-desktop-graphics-audio-and-ui-renderer.md)), and never from a theme folder.
- ADR-0070's cost bound holds whatever the application registers: at most the renderer's leading blur chain and
  one final pass, inside the ambient working image.
- Only the renderer knows whether an effect can run: whether its program compiled for this device, and whether
  the target is one it can draw.
- The same theme draws the same thing wherever the same effect is registered, and its fallback everywhere else.
- The interface is `experimental` under [ADR-0023](0023-public-api-surface-and-media-error.md)'s stability rule.

## Considered options

1. **Substitute in Umbra.** The application tells the player which effects exist, and Umbra sends the port
   either the effect or the fallback. Rejected: Umbra cannot know that a program failed to compile or that a
   target cannot host it, the registry would need a C ABI of its own, and the web renderer takes its stacks from
   the theme projection, not from the port.
2. **A draw callback.** The application receives the device and the working texture and draws by itself.
   Rejected: it exposes SDL_GPU and Metal objects, has no pass bound, and differs for every backend.
3. **Shader source compiled on desktop at run time.** Rejected: it puts a shader compiler in the application,
   against ADR-0030.
4. **A description of one pass, registered with the renderer, which chooses between the effect and the
   fallback.** Chosen.

## Decision

### What a registration holds

An application registers a **description** with its renderer. The four fields are the same in every renderer:

| Field | Meaning |
|-------|---------|
| name | The name themes use, in the theme format's grammar for effect names |
| blur | The leading blur the effect asks the renderer to run first, as 0 to 25 per cent of the shorter side of the player box. It is the built-in ambient blur, with the same working sizes |
| passes | The final passes the effect needs, each as native code for the renderer. The budget is exactly one |
| parameters | Up to sixteen named numbers, each with a default. The order is the order of the slots the code reads |

A description is checked when it is registered. The name follows the grammar, the parameter names follow the
theme format's name grammar and are unique, there are at most sixteen, the blur is in range, and there is exactly
one pass. A description that fails a check is not registered, and the check says which rule failed. A name
registers once; a second description with the same name is refused.

A description with two passes is refused for asking more than the budget, so a stack that names it draws its
fallback. The list is there so that a later budget can admit more without a second interface.

### When the effect draws

The renderer draws the effect when all of these hold. Otherwise it draws the stack's fallback, exactly as if the
stack had held only those operations.

- The target is the ambient fill.
- A description with the effect's name is registered.
- The description declares every parameter the theme passes. A theme written for a newer effect therefore gets
  its fallback, not an approximation.
- The pass compiled and linked on the renderer's device.

A parameter the theme leaves out takes its default. The rules of ADR-0070 that replace ambient fill with the
solid colour come first and are unchanged.

A glass surface whose stack names an effect draws the fallback. On the web its backdrop is the browser's
`backdrop-filter`, which no WebGL program can join, and the desktop renderer does not draw glass yet. A renderer
that can sample the backdrop may lift this later.

### What the pass receives and returns

The pass is a fragment program drawn once over the whole working image.

- **Input image.** The working image after the leading blur chain, or the sampled picture when the blur is 0,
  with linear filtering and clamped edges. The first row is the top of the picture.
- **Extent.** Four numbers: the working width and height, then the width and height of the player box in
  backing pixels.
- **Parameters.** Sixteen numbers in the order of the description, as four vectors of four.
- **Output.** Red, green and blue in the working image's encoding, which is SDR. The renderer keeps alpha at 1,
  so the result is opaque and cannot exceed SDR reference white.

There is no clock and no second texture: a stack is static, as ADR-0070 requires, and the ambient fill
cross-fades between samples by itself.

### Desktop

`lux::desktop_ui::DesktopWindowOptions` gains `video_effects`, a list of `VideoEffect`. A pass holds the SPIR-V
and MSL that SDL_shadercross produced from the application's HLSL at build time, with `main` as its entry point,
the image and its sampler at `t0` and `s0` of space 2, and one constant buffer at `b0` of space 3 holding the
extent and the parameters. `CheckVideoEffect` returns the registration check, so an application can assert it in
its own tests. The window registers the usable descriptions with each presenter it is given.

`penumbra::VideoFilterStack` gains `effect`, a name and its named numbers, and `penumbra::kApiVersion` rises.
The built-in members of the stack remain the validated fallback, so a port without effects ignores the new
member and draws what it drew before.

### Web

`<lux-player>` gains `registerVideoEffect(effect)`, which returns the registration check as a string. A pass
holds a WebGL 2 fragment source that reads `image`, `extent` and `parameters[4]`, takes `position` from the
renderer's vertex stage and writes `colour`. The element compiles it when the ambient renderer has a context,
and again after a restored context.

### Apple platforms and Android

Their renderer issues add the same description, with a function from the application's Metal library and an AGSL
source from API 33 as the pass. The selection rules above apply unchanged.

## Consequences

- The port contract changes: `VideoFilterStack::effect`.
- The fallback decision has one home, the renderer, and one rule set shared by every renderer.
- An effect cannot be translucent, cannot animate by itself and cannot run on glass. Each is a later extension of
  an `experimental` interface.
- The cost of the single pass is the application's: the renderer bounds the pixels and the pass count, not the
  program. The rule that a late video frame during the ambient pass switches to the solid colour still applies.
- A theme cannot find out whether its effect ran. That is by design: the fallback is the portable look.
- Desktop effects need the application to run SDL_shadercross in its build.

## Pros and cons of the options

### Substitute in Umbra

- Good, because the renderer receives a single stack.
- Bad, because compile failures and target limits are unknown to Umbra, and the web path does not pass
  through the port.

### A draw callback

- Good, because any effect is possible.
- Bad, because the cost bound of ADR-0070 is lost and the interface is tied to one graphics backend.

### Run-time shader source on desktop

- Good, because an application needs no build step.
- Bad, because it ships a compiler.

### One-pass descriptions chosen by the renderer

- Good, because the bound is enforced by construction and checked at registration.
- Good, because every renderer applies the same rules to the same four fields.
- Bad, because the pass code is written once per shading language.

## References

- [ADR-0070](0070-size-the-player-from-a-preferred-aspect-ratio-and-fill-the-frame-through-bounded-filter-stacks.md),
  "Filters".
- [Desktop video](../architecture/desktop-video.md) and the [web player element](../architecture/web-player-element.md)
  describe each renderer's side.
