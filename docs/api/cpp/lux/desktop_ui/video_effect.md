\file lux/desktop_ui/video_effect.h
Registered video effects for the desktop renderer. **Stability: experimental.** The interface may change in any
release before 1.0.

\var lux::desktop_ui::kMaxVideoEffectParameters
The largest number of parameters an effect declares.

\var lux::desktop_ui::kMaxVideoEffectBlurPercent
The largest leading blur an effect asks for, in hundredths of the shorter side of the player box.

\var lux::desktop_ui::kVideoEffectPassBudget
The number of final passes an effect has: exactly one.

\struct lux::desktop_ui::VideoEffectParameter
One number that the effect's pass reads.

\var lux::desktop_ui::VideoEffectParameter::name
The name a theme uses for the parameter: a lower-case letter followed by lower-case letters, digits and
underscores, at most 32 characters. Names are unique within an effect.

\var lux::desktop_ui::VideoEffectParameter::default_value
The value the pass receives when the theme leaves the parameter out. It must be finite; zero by default.

\struct lux::desktop_ui::VideoEffectPass
The compiled fragment stage of one final pass. Compile it from HLSL with SDL_shadercross at build time, with
`main` as the entry point. The pass declares the input image as `Texture2D<float4>` at `t0` and its sampler at
`s0`, both in space 2, and one constant buffer at `b0` in space 3 that holds a `float4` extent followed by
`float4 parameters[4]`. The extent is the working width and height, then the width and height of the player box
in backing pixels. Parameter `n` of the effect is component `n % 4` of `parameters[n / 4]`. The stage input is
`SV_Position` and `TEXCOORD0`, which runs from zero at the top left of the picture to one at the bottom right.
The pass writes red, green and blue in non-linear sRGB; the renderer keeps alpha at one.

\var lux::desktop_ui::VideoEffectPass::spirv
The SPIR-V module, used by the Vulkan renderer.

\var lux::desktop_ui::VideoEffectPass::msl
The Metal Shading Language source as UTF-8 text, with `main0` as the entry point that SDL_shadercross emits,
used by the Metal renderers. A pass needs at least one of the two forms, and a renderer that lacks its form
draws the fallback.

\struct lux::desktop_ui::VideoEffect
A native effect that a theme names as `{"op": "effect", "name": ...}` in a filter stack
([ADR-0083](../../../../adr/0083-register-native-effects-as-one-pass-descriptions-and-choose-the-fallback-in-the-renderer.md)).
The renderer draws it in the ambient fill when the theme passes only parameters that the effect declares and the
pass compiles on the device. In every other case it draws the stack's fallback.

\var lux::desktop_ui::VideoEffect::name
The name themes use: three to eight segments separated by full stops, at most 128 characters, such as
`com.example.effect.ripple`.

\var lux::desktop_ui::VideoEffect::blur_percent
The blur the renderer runs before the pass, as a standard deviation in hundredths of the shorter side of the
player box, from zero to kMaxVideoEffectBlurPercent. Zero, the default, gives the pass the sampled picture.

\var lux::desktop_ui::VideoEffect::passes
The final passes. The budget is kVideoEffectPassBudget, so an effect with any other count is refused and its
stacks draw their fallback.

\var lux::desktop_ui::VideoEffect::parameters
The parameters in the order of the slots the pass reads, at most kMaxVideoEffectParameters.

\enum lux::desktop_ui::VideoEffectCheck
The result of checking an effect before it is registered.

\var lux::desktop_ui::VideoEffectCheck::kUsable
The effect can be registered.

\var lux::desktop_ui::VideoEffectCheck::kName
The name does not follow the grammar.

\var lux::desktop_ui::VideoEffectCheck::kParameters
There are too many parameters, or one has a repeated or malformed name or a default that is not finite.

\var lux::desktop_ui::VideoEffectCheck::kBlur
The blur is outside zero to kMaxVideoEffectBlurPercent.

\var lux::desktop_ui::VideoEffectCheck::kPasses
The effect does not have exactly one pass, or the pass holds neither SPIR-V nor MSL.

\fn VideoEffectCheck lux::desktop_ui::CheckVideoEffect(const VideoEffect& effect)
Checks an effect against the registration rules without registering it. A window ignores an effect that does not
return VideoEffectCheck::kUsable, so assert the result in the application's tests.
