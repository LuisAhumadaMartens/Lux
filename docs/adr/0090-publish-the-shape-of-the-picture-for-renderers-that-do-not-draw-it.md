# 0090 — Publish the shape of the picture for renderers that do not draw it

- **Status:** Accepted on merge
- **Date:** 2026-12-28
- **Deciders:** Lux maintainers
- **Issue:** [#2284](https://github.com/LuisAhumadaMartens/Lux/issues/2284), decision 157

## Context

[ADR-0070](0070-size-the-player-from-a-preferred-aspect-ratio-and-fill-the-frame-through-bounded-filter-stacks.md)
gives every renderer three ways to fit the picture in the player box, `contain`, `cover` and `stretch`, and says
that all three exist natively on every platform. That holds where the renderer draws the picture or the platform
places it: the desktop presenters draw it, a browser applies `object-fit`, and an Apple layer has a video gravity.

It does not hold on Android. [ADR-0076](0076-draw-android-video-into-the-application-window.md) has the
application own a `SurfaceView` and hand its window to the port, and `MediaCodec` renders into it.

- `MediaCodec` scales each output buffer to the whole surface. Its two scaling modes stretch or crop. Neither
  leaves bars, and neither applies the sample aspect ratio.
- `MediaFormat.KEY_ROTATION` turns the picture, but the surface keeps its shape, so a clip recorded upright fills a
  wide view stretched (#2284).
- Only a view can leave bars, by taking the shape of the picture. The Compose renderer knows the box and
  `video_fit`. It does not know the shape of the picture.

Umbra knows it. The playback state machine reports the upright display size to the UI machine through an internal
accessor, which decision 157 chose over a public `videoWidth` and `videoHeight`. The UI machine keeps only the
latches of the preferred aspect ratio, so nothing a renderer reads carries the shape of the picture on screen.

## Decision drivers

- A rotated, anamorphic or narrow picture has its true shape on every platform.
- No new public player API while decision 157 stands.
- The latch rules of ADR-0070 keep their meaning: an ad or a rendition switch does not resize the box.
- A port needs no code and the port contract does not change.
- An adaptive switch between renditions of one shape does not resize a surface.

## Considered options

1. **A — Publish the aspect ratio of the picture in the `modes` section,** beside `video_fit`.
2. **B — Publish it in the `size` section,** beside the preferred aspect ratio.
3. **C — Add `videoWidth` and `videoHeight` to the player,** through the C ABI and every binding.
4. **D — Have the Android port place the picture itself,** by composing into a child `SurfaceControl`.
5. **E — Have the port ask the embedder for a surface size** through a new call in the port contract.

## Decision

Chosen option: **A**.

The `modes` section gains `picture_aspect_ratio`, which is `null` or `{"width": w, "height": h}`, two positive
integers in lowest terms. It is the display aspect ratio derived from the picture geometry that the player reports.
The player already accounts for the sample aspect ratio. Container rotation needs the display geometry support
tracked in [#2282](https://github.com/LuisAhumadaMartens/Lux/pull/2282).

- **It follows the picture.** Every reported change sets it: a rendition of another shape, an ad creative, a new
  period. It is not latched, the dynamic bounds do not limit it, and the sizing mode and the presentation do not
  affect it.
- **Shapes within 1% are one shape.** A ratio that differs from the published one by less than 1% leaves the member
  as it is, as ADR-0070 rules for the latch. A ladder whose rungs round their sizes differently therefore
  publishes one ratio.
- **It is empty without a picture.** A new load and a cleared source set it to `null`. A picture without a usable
  size leaves it as it is.
- **A renderer that draws the picture ignores it.** So does one whose platform places the picture. The member is
  for a renderer that hands a surface to a decoder.

Such a renderer places the surface inside the player box, centred:

| `video_fit` | Surface |
|-------------|---------|
| `contain` | The largest rectangle of the ratio that fits in the box. The fill shows around it. |
| `cover` | The smallest rectangle of the ratio that covers the box, clipped to the box. |
| `stretch` | The whole box. |

While the member is `null` the surface takes the whole box. The preferred aspect ratio of the box still comes from
the `size` section. The Android port asks the embedder for nothing, and `Port::SetVideoOutput` keeps its meaning.

This replaces one sentence of ADR-0070, that all three fits exist natively on every platform. The rest of that
ADR stands.

## Consequences

- The `modes` version rises when the published picture shape changes. The `size` version still follows the preferred
  ratio and can rise when a new load or period resets the latch.
- The shared UI vectors, the web schema and the Kotlin decoder gain the member. Older sections lack it, and a
  reader then takes `null`.
- `LuxPlayerView` has to place its `SurfaceView` by the table. Until then an application sizes the view from
  `LuxUi.modes`.
- An application that uses no `LuxUi` cannot learn the shape. A public `videoWidth` and `videoHeight` remain the
  open alternative of decision 157.
- The pixel size of the picture is not published. A renderer needs the shape, not the size.

## Pros and cons of the options

### A — The `modes` section

- Good: `video_fit` and the fill are already there, and every binding already reads the section.
- Good: no public player API, no port contract change and no new section number.
- Bad: only a renderer built on the UI projection can use it.

### B — The `size` section

- Good: the two ratios sit together.
- Bad: the section would change on an ad and on a rendition switch, which ADR-0070 rules out for the preferred
  ratio, and its version is the cue for a resize transition.
- Bad: the Android binding does not read the section yet.

### C — `videoWidth` and `videoHeight`

- Good: the shape of the HTML media element, and usable without the UI projection.
- Bad: a public API on four bindings, which decision 157 left to the maintainer.
- Bad: every renderer would repeat the sample aspect ratio, rotation and 1% rules.

### D — A child `SurfaceControl`

- Good: the port would fit and turn the picture as the desktop presenters do, with no help from the view.
- Bad: `SurfaceControl` needs API 29 and the minimum is 28, and it replaces the output path of ADR-0076.

### E — A size request from the port

- Good: works for an application without the UI projection.
- Bad: a new port call and C ABI callback for one platform, and the port does not know `video_fit`.

## References

- [`MediaCodec.setVideoScalingMode`](https://developer.android.com/reference/android/media/MediaCodec#setVideoScalingMode(int))
- [`MediaFormat.KEY_ROTATION`](https://developer.android.com/reference/android/media/MediaFormat#KEY_ROTATION)
- [UI projection, `modes`](../architecture/ui-projection.md#modes)
