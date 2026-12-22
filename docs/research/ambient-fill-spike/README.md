# Ambient fill spike

**Status:** throwaway measurement code for #1660. It is not built, tested or shipped.
[Theming, video sizing and filters](../theming-sizing-and-filters.md) reports the results, and
[ADR-0070](../../adr/0070-size-the-player-from-a-preferred-aspect-ratio-and-fill-the-frame-through-bounded-filter-stacks.md)
uses them.

## Web

`run.mjs` serves `page.html`, `page.css` and `page.mjs` from a local server and drives them in the Playwright
browser builds. For each engine it records:

- the interval between animation frames for a solid fill, for ambient fills drawn through a two-dimensional
  canvas and through WebGL at several sizes and rates, and for a glass dock made with `backdrop-filter`;
- the time to replace 400 custom properties in a constructed style sheet and recompute style for 200 elements;
- the time to parse a 64 kB theme document;
- which styling and icon mechanisms a content security policy of `style-src 'self'` and `img-src 'self'` allows.

```sh
ffmpeg -f lavfi -i "testsrc2=size=1440x1080:rate=60" -t 8 -c:v libx264 -pix_fmt yuv420p -b:v 6M media.mp4
ffmpeg -f lavfi -i "testsrc2=size=1440x1080:rate=60" -t 8 -c:v libvpx-vp9 -b:v 6M -pix_fmt yuv420p media.webm
LUX_SPIKE_MEDIA_DIR=. LUX_SPIKE_SECONDS=10 node docs/research/ambient-fill-spike/run.mjs
```

`LUX_PLAYWRIGHT_PATH` names a Playwright module when none is installed beside the script, and
`LUX_SPIKE_ENGINES` limits the run to a comma-separated list of `chromium`, `firefox` and `webkit`. Without
`LUX_SPIKE_MEDIA_DIR` the page plays a stream captured from a canvas, which makes the frame copy several times
slower than decoded video and is not what the note reports.

If Playwright Firefox reports a missing profile folder on macOS, run it with a fresh `CFFIXED_USER_HOME`.
This command uses the decoded VP9 clip and limits the run to Firefox.

```sh
CFFIXED_USER_HOME="$(mktemp -d)" LUX_SPIKE_ENGINES=firefox \
  LUX_SPIKE_MEDIA_DIR=. LUX_SPIKE_SECONDS=10 node docs/research/ambient-fill-spike/run.mjs
```

## Metal

`metal_spike.swift` blurs a 1920 by 1080 texture into 1920 by 1080 and 3840 by 2160 outputs in four ways and
prints the GPU time of each command buffer.

```sh
xcrun swiftc -O docs/research/ambient-fill-spike/metal_spike.swift -o metal_spike
./metal_spike
```

To measure an iPhone, an iPad or an Apple TV, build the same file into an app target for the device; the
simulator renders with the Mac's GPU and says nothing about the device.
