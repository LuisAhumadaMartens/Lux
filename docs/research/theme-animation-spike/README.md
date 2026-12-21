# Theme animation spike

**Status:** throwaway measurement code for #1660. It is not built, tested or shipped.
[Theming, video sizing and filters](../theming-sizing-and-filters.md) reports the results, and
[ADR-0069](../../adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md) uses them.

## Web

`run.mjs` serves `page.html`, `page.css` and `page.mjs` from a local server and drives them in the Playwright
browser builds. The page draws icons over a playing video, each icon one path of 24 cubic curves, and animates
them with one animation primitive at a time. The combined run uses transform, opacity, scripted path and
clip morphs, stroke draw and an animated gradient. For each engine it records:

- which properties the Web Animations API animates, whether the path `d` property is one of them, and whether
  `linear()` easing and `color-mix(in oklch, …)` are supported, with and without a content security policy of
  `default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self'; media-src 'self'`;
- the interval between animation frames for each primitive, and the time the script takes for the primitives
  that are set from script;
- whether a font built as a `FontFace` from bytes in memory loads and applies under that policy.

```sh
ffmpeg -f lavfi -i "testsrc2=size=1920x1080:rate=60" -t 8 -c:v libx264 -pix_fmt yuv420p -b:v 6M media.mp4
ffmpeg -f lavfi -i "testsrc2=size=1920x1080:rate=60" -t 8 -c:v libvpx-vp9 -b:v 6M -pix_fmt yuv420p media.webm
LUX_SPIKE_MEDIA_DIR=. LUX_SPIKE_SECONDS=10 LUX_SPIKE_FONT=/path/to/a/font.ttf \
  node docs/research/theme-animation-spike/run.mjs
```

`LUX_PLAYWRIGHT_PATH` names a Playwright module when none is installed beside the script.
`LUX_SPIKE_ENGINES` limits the run to a comma-separated list of `chromium`, `firefox` and `webkit`, and
`LUX_SPIKE_COUNTS` sets how many icons animate at once, by default 2 and then 12. Without `LUX_SPIKE_MEDIA_DIR`
no video plays, and without `LUX_SPIKE_FONT` the font check is skipped. The font file is read at run time and is
not part of the repository.

## Desktop

`morph_spike.swift` measures what a renderer with no animation engine does for each frame of a path morph: it
interpolates two paths of 24 cubic curves, flattens the result, accumulates coverage into an 8-bit mask at three
sizes, and uploads the mask to a Metal texture. It also draws the same path as a partly drawn stroke.

```sh
xcrun swiftc -O docs/research/theme-animation-spike/morph_spike.swift -o morph_spike
./morph_spike
```

The processor work is plain Swift and says nothing about a phone or a television until it is built and run
there.
