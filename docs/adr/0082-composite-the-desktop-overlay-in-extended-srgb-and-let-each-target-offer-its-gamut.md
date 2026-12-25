# 0082 — Composite the desktop overlay in extended sRGB and let each target offer its gamut

- **Status:** Accepted on merge
- **Date:** 2026-12-25
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #1758

## Context

[ADR-0069](0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md) resolves every theme into three
palettes, sRGB, Display P3 and Rec. 2020, and tells a renderer to draw the widest one that both the display and the
renderer support, switching the whole palette when either changes. The web, SwiftUI and Compose renderers choose
through the platform. The desktop renderer ([#1758](https://github.com/LuisAhumadaMartens/Lux/issues/1758)) always
drew the sRGB palette, because both desktop presenters write encoded sRGB into an 8-bit target.

The work was sent back twice with the same reading: the presenters would have to stop compositing in sRGB, and the
Penumbra port contract would have to report the display. Neither is so.

- ADR-0069 checks contrast by converting both colours to extended encoded sRGB without clipping and compositing
  there. Encoded sRGB is therefore already the space in which a theme's guarantees are stated, for all three
  palettes.
- An overlay vertex carries its colour as four floats. Nothing in the frame format limits a channel to the range
  from 0 to 1.
- The limit is the target. The Metal presenter draws a window into `BGRA8Unorm` tagged sRGB. The SDL_GPU presenter
  draws SDR into 8-bit `UNORM`, and its UI shader clamps a colour to that range before it decodes it for the HDR10
  and extended-linear targets.
- The overlay interface (`OverlaySource`, `OverlayTargetInfo`) belongs to the desktop port. The port contract in
  `penumbra/interface` does not mention it, and the other ports choose a palette in their own renderers.
- AppKit says whether a screen shows Display P3 (`NSScreen canRepresentDisplayGamut:`), and has no value for
  Rec. 2020. SDL 3 has no query for a display's primaries, and an SDR swapchain on Windows or X11 is not colour
  managed.

## Decision drivers

- The picture of the default theme on an sRGB target must not change, so every existing golden stays valid.
- A colour that reaches the screen must be the palette's colour. A silent clip would break the contrast a theme was
  accepted with.
- The video path stays as it is: no extra conversion for video pixels and no new shader variant per gamut.
- No change to the Penumbra port contract or to any public API.
- A display change switches the whole palette before a frame is built, never part of one.
- CI must be able to prove the wide path without a wide display.

## Considered options

1. **A — Tag the target Display P3 and convert everything to it.** The layer or swapchain takes a Display P3 colour
   space, and the video and UI shaders convert their output to it.
2. **B — Keep encoded sRGB as the compositing space and extend its range.** The renderer converts the palette it
   drew to extended sRGB, and a target that stores values outside 0 to 1 offers a wider gamut.
3. **C — Always composite in extended linear light.** Every window uses a half-float linear target, as the HDR path
   does.
4. **D — Leave the desktop at sRGB.**

## Decision

Chosen option: **B**, because it is the only one that widens the interface colours without touching a video pixel,
and because it composites in the space in which ADR-0069 already states its contrast rule.

### The compositing space

Both presenters keep compositing in encoded sRGB. An overlay colour is an encoded sRGB value that may lie outside
0 to 1. The renderer converts each colour of the palette it selected with `umbra::theme::ToExtendedSrgb`, so the sRGB
palette is unchanged and a Display P3 or Rec. 2020 colour keeps its negative or greater-than-one channels. Video
pixels, caption colours and bitmap images are sRGB values as before.

### What a target offers

Each presenter states the widest gamut it can show, once for every overlay it asks for, in
`OverlayTargetInfo::gamut` (`OverlayGamut`: sRGB, Display P3 or Rec. 2020). The value is the narrower of two limits:
what the display shows and what the target stores. `PresenterCapabilities::overlay_gamut` repeats the current value
for statistics. A target clips what it cannot store, so a source must not draw a palette wider than the one offered.

| Target | Stores | Offers |
|--------|--------|--------|
| Metal window on an Apple GPU | `BGR10_XR` tagged extended sRGB, −0.75 to 1.25 in each channel | The screen's gamut, at most Display P3 |
| Metal window on another GPU | `BGRA8Unorm` tagged sRGB | sRGB |
| SDL_GPU, `SDR` composition | 8-bit `UNORM` | sRGB |
| SDL_GPU, `HDR_EXTENDED_LINEAR` and `HDR10_ST2084` | Half-float linear light, or the BT.2020 container | The display's gamut |

- **Metal.** The window's drawable is `BGR10_XR` with the extended sRGB colour space wherever the device supports
  the format (`MTLGPUFamilyApple2`), whatever screen the window is on, so a move between screens changes only the
  offered gamut and never the pipelines. The format has the same four bytes for each pixel as before and no alpha,
  which an opaque layer does not need. Its range holds every Display P3 colour (the green primary needs −0.51) and
  not Rec. 2020 (its green primary needs −0.79), so the offer stops at Display P3. The screen's gamut comes from
  `NSScreen canRepresentDisplayGamut:` and is read again on every display event.
- **SDL_GPU.** The `SDR` composition offers sRGB on every platform, because the target cannot hold more and, on
  Windows and X11, nothing would map it to the display. While the presenter shows HDR video in the HDR10 or
  extended-linear composition, the target holds any colour, and the offer is the display's gamut. `ui.frag` decodes
  the sRGB curve with the sign kept and without a clamp. The display's gamut is read on macOS only; Windows and
  Linux report sRGB until the port can read a display's primaries.
- **Rec. 2020.** No desktop platform reports a Rec. 2020 display today, so no window selects that palette yet. The
  path exists and is tested through an offscreen HDR10 target.

### The renderer follows the offer

`UiOverlayBuilder` passes the target's description to the hook it calls before each build. `DesktopUi` compares the
offered gamut with the one it last saw. On a change it selects the matching palette on the theme feed, rebuilds its
style and composes the frame again, all before the overlay is built, so one frame is never drawn from two palettes.
If the feed refuses the palette, the renderer keeps the one it had. `DesktopWindow` shares the theme with the player
again after a change, and `lux-cli --evidence` writes a `palette` line that names the palette of the last frame.

`ToExtendedSrgb` and the rest of `colour.cc` move from the theme resolver's library to the theme runtime library,
because a desktop player links only the runtime and draws compiled themes.

### What does not change

- The video fill stays an 8-bit sRGB colour, because `VideoColour` in the port contract is one.
- The offscreen targets that the goldens use stay 8-bit and offer sRGB. A test asks for a wide offscreen target
  through `offscreen_display_gamut`.

## Consequences

**Positive**

- A Mac with a Display P3 screen draws the Display P3 palette of every theme, with the contrast the theme was
  checked for, and returns to sRGB when the window moves to an sRGB screen.
- No golden changes: an sRGB target receives the same vertex colours as before.
- The port contract, the C ABI and every public header are untouched.
- The wide path is tested without a wide display: an offscreen `BGR10_XR` target and offscreen HDR targets are read
  back and compared with the expected extended values.

**Negative / costs**

- Every Metal window on an Apple GPU now has a 10-bit extended-range drawable, also on an sRGB screen. The energy
  use of that drawable against `BGRA8Unorm` has not been measured on a device.
- The SDL_GPU presenter draws a wide palette only while it shows HDR video, so the palette can change when playback
  moves between SDR and HDR content. Windows on macOS use the Metal presenter, which has no such change.
- Windows and Linux stay at sRGB.

**Follow-ups**

- Read the display's primaries on Windows (DXGI output description) and on Linux (the Wayland colour-management
  protocol), so the HDR compositions there can offer more than sRGB.
- Measure the energy use of the extended-range drawable on a MacBook.

## Pros and cons of the options

### A — Tag the target Display P3 and convert everything

- Good, because an 8-bit or 10-bit target without extended range would do.
- Bad, because every video shader needs a primaries conversion that depends on the display, and the video golden
  for one stream would differ from display to display.
- Bad, because blending would move to a space in which ADR-0069 does not state its contrast rule.

### B — Keep encoded sRGB and extend its range

- Good, because video output, blending and every sRGB colour stay bit for bit what they were.
- Good, because the compositing space is the one the contrast check uses.
- Bad, because it needs a target with extended range, which SDL_GPU offers only in its HDR compositions.

### C — Always composite in extended linear light

- Good, because one target format would serve SDR, wide gamut and HDR.
- Bad, because blending in linear light changes the weight of all antialiased text and every translucent surface,
  so every golden changes.
- Bad, because a half-float drawable doubles the memory of every window and takes the extended-range display path
  for SDR video.

### D — Leave the desktop at sRGB

- Good, because nothing changes.
- Bad, because a theme's Display P3 colours never reach the desktop player, on the hardware where they are most
  common.

## References

- [ADR-0069](0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md), "Colour output and
  contrast" and "Renderers".
- [ADR-0030](0030-desktop-graphics-audio-and-ui-renderer.md), "Presenter boundary" and "Video path and colour".
- [Desktop UI renderer](../architecture/desktop-ui.md#styling-and-the-literal-lint) and
  [desktop presenters](../architecture/desktop-presenters.md).
- Apple, [`MTLPixelFormatBGR10_XR`](https://developer.apple.com/documentation/metal/mtlpixelformat/bgr10_xr) and
  [`canRepresentDisplayGamut:`](https://developer.apple.com/documentation/appkit/nsscreen/canrepresent(_:)).
- [CSS Color Module Level 4](https://www.w3.org/TR/css-color-4/), predefined colour spaces.
