# Web demo

**Package and product names may change before 1.0.0.** No package will be published before then;
see [ADR-0041](../adr/0041-releases-and-package-publication.md).

The web demo is a static page that runs the Lux engine in the browser. It is published at
[lux.cat/demo](https://lux.cat/demo/) by the Pages workflow and is also the place where the generated
[settings panel](../architecture/web-settings-panel.md) is mounted.

## What it offers

- **Stream box.** Accepts an `http` or `https` address of an HLS playlist, a DASH manifest or a media file. A
  malformed address, a non-web scheme or an address that carries a user name and password is rejected with an
  explanation. A network failure from the player is reported with the cross-origin requirement, because the
  server must send `Access-Control-Allow-Origin` and an `https` page cannot load `http` media.
- **Subtitle box.** An optional address of a SubRip, WebVTT, TTML, or ASS file. The page adds it to the player
  with `addTextTrackFromUrl` after it sets the stream, shows it at once and lists it in the captions menu under
  its filename. The subtitle server must allow cross-origin requests as well. A file that cannot be fetched or
  parsed is dropped by the engine, so the captions menu simply does not list it. A subtitle address obeys the same
  rules as a stream address, and a bad one is explained before anything loads.
- **Presets.** Public test streams from `tools/site/demo/presets.json`. Each preset records its source page and
  its terms, and both appear next to the preset in the page. A preset may carry `outputPath` (`mse` or `webcodecs`),
  which sets `engine.output_path` for that stream and gives the chosen setting back to the next one. The VP8 and
  Vorbis WebM preset plays on the WebCodecs path. The build copies its file from the conformance set to
  `demo/media/vp8-vorbis.webm`, and the preset points at the deployed copy.
- **Permalinks.** The address bar always holds the current stream and the settings that differ from their
  defaults. A preset is stored as `?preset=<id>`, any other stream as `?src=<url>`, a subtitle file as
  `&sub=<url>`, and settings as `#set.<key>=<value>`, the format that the settings panel already reads. Opening a permalink selects the stream
  and applies the settings but does not start playback, because browsers refuse unattended playback.
- **Theme switcher.** Pick a theme below the player or use **Previous** and **Next** to cycle through them.
  The demo reads the names, option choices and defaults from the official theme manifests. Option controls
  appear when the selected theme declares them. The stream keeps playing as you make changes. Options from
  other themes stay in the permalink and take effect again when applicable. If two themes declare the same
  option and the new theme excludes the selected value, the new theme uses its own default.
- **Preview settings.** Set the skip step in seconds, choose whether playback statistics can be opened, allow a
  swipe on the video to enter or leave fullscreen, or choose the orientation for fullscreen on a phone. The
  permalink carries these settings along with the theme selections. **Reset preview settings** restores the default theme and resets the options and preview settings.
  A build without the engine can still record these choices.
- **Sample ad.** **Play a sample ad** starts a short ad break in the player and returns to the video afterwards,
  at the position it left. The choices beside the button decide whether the break starts muted (on by default),
  holds one or two ads, can be skipped after five seconds and has a link. The permalink carries the choices that
  differ from the defaults. See [the sample ad](#the-sample-ad).
- **Statistics overlay.** Holding the settings button and entering the code shown opens the numbers and
  graphs of the loaded stream. Its copy button adds the output path the engine chose with its reason code, the engine
  build, and whether the page is cross-origin isolated. Clear **Allow statistics** to remove that way in.
- **Settings.** Every key in the schema appears in the panel. Keys that apply on the next load or on restart are
  held until the engine is restarted.

The page is responsive and uses native form controls. On television browsers, use Up and Down to move between
presets and Left and Right to move between the theme preview controls.

## The sample ad

The sample ad lets anyone try the ad controls by hand. It loads no ad SDK and asks no ad server for anything. The
two ads are the first ten seconds of each [sample film](../guides/sample-films.md) on `media.lux.cat`, which
allows that origin only on `lux.cat`, so a copy of the demo served elsewhere cannot play them.

The page runs the break with the public player element, as
[a page with its own ad provider](../architecture/web-player-element.md) does:

- It plays the ad in a second `LuxPlayer`, on a `<video>` inside the element's `adContainer`, capped at 720p. The
  video's player is only paused, so it keeps its position, buffer and tracks. A player with no stream chosen loads
  the first preset.
- It reports the break with `reportAdEvent`, so the element draws the ad controls of the selected theme, and it
  answers the `uieffect` requests to pause, resume, skip and follow the link. A theme changed during the break
  keeps the ad. A new stream ends it.
- The ad follows the player's volume and mute. It sets the `muted` property of its `<video>` as well, because
  iPhone Safari ignores writes to `volume`. A break that started muted and that nobody changed gives the earlier
  mute state back.

The official themes show an Unmute button on a muted ad. `classic`, `inline` and `edge` show their usual mute
button, pressed. The constants of the `uieffect` kinds come from the `lux/ui-binding` entry of the demo's import
map, which is `lux_ui.mjs`.

## The homepage player

The player at the top of [lux.cat](https://lux.cat/) loops a two-second test pattern with a tone. It ships in
two encodings, both at `demo/media/hero/`, so that every browser shows the same picture:

- A browser with `MediaSource` loads `hero.webm` (VP8 and Opus) and plays it on the WebCodecs path. The sound
  is Opus because WebKit's `AudioDecoder` does not decode Vorbis.
- A browser with only `ManagedMediaSource`, such as Safari on iPhone, loads `index.m3u8`, fragmented MP4 with
  H.264 and AAC. The engine plays it through Media Source Extensions, which cannot take WebM there.

The files are committed, and `tools/site/demo/media/generate_hero.sh` makes them again with FFmpeg.

The homepage **Theme** selector uses the same official catalogue as the demo. A selection made before Play
applies when the preview starts. Changing it during playback switches the compiled theme on the current player.
The guide examples link to presets in the same demo.

## Threading and isolation

GitHub Pages cannot set the `Cross-Origin-Opener-Policy` and `Cross-Origin-Embedder-Policy` headers that
`SharedArrayBuffer` needs. The demo therefore always runs the single-threaded engine build, as
[ADR-0037](../adr/0037-wasm-threading-and-cross-origin-isolation.md) specifies for hosts without those headers.
It does not use a service worker to fake isolation, so the page shows the same behaviour that an integrator on
an ordinary site sees. The threaded build is not part of the Pages artefact.

## The engine in the Pages artefact

The page loads `engine/lux_web_bindings.mjs` and its `.wasm` file next to itself. Every deployment from `main`
builds the single-threaded `wasm-release` engine in the `engine` job of the Pages workflow, passes it to
`demo/build.mjs --engine` and publishes it inside the artefact. The job runs only for deployments: pull requests
build the documentation site without the engine, and the WebAssembly CI job publishes a `demo-preview` artefact
with the engine instead, so a reviewer can download and serve it. A build without the engine reports that the
playback engine is not part of it, and presets, permalinks and settings still work. To build a complete copy
locally:

```sh
cmake --workflow --preset wasm-release
node tools/site/demo/build.mjs --output demo-site --engine build/wasm-release/web
```

The build script copies the page, the SDK modules from `web/`, the icons and the design tokens. It finds the SDK
modules by following the relative imports of the import map targets in `index.html`, so a new module that an SDK
module imports is copied without a list to update. An import that does not resolve under `web/` fails the build.
Serve `demo-site` from any static server.

## Servers that hide their range headers

Browsers hide response headers that a cross-origin server does not list in `Access-Control-Expose-Headers`.
Most public media hosts expose neither `Accept-Ranges` nor `Content-Range`. The web port therefore treats a
response with a known length and no visible `Accept-Ranges` as seekable, and trusts a `206` response to a range
request even when `Content-Range` is hidden; see [the web port](../architecture/web-port.md). The progressive
presets depend on this.

## Import rule

The demo is a thin embedder. It imports only the specifiers in the import map of `index.html`
(`lux`, `lux/player-element`, `lux/ui-binding`, `lux/settings-panel`, `lux/output-selection`, `lux/wasm-loader`
and `lux/fetch-transport`) and its own modules. A unit test fails on any other import, so behaviour the demo needs
belongs in the SDK.

## Checks

| Check | Where it runs | What it covers |
| --- | --- | --- |
| `tools/site/scripts/demo.test.mjs` | Pages workflow, `pnpm test` | Permalinks, sample ad choices, address validation, preset schema, build output, theme list, import rule, preset probe |
| `tools/site/scripts/demo.browser.test.mjs` | Pages workflow, and the WebAssembly CI job with the built engine | The page in headless Chromium on desktop, iPhone and Android phone profiles, with a fake player and, in CI, the real bindings, including every official theme through the switcher during playback |
| `tools/site/scripts/website-policy.browser.test.mjs` | Pages workflow, on the assembled site | Every policed page loads without a policy violation; documentation search, the playground's engine and theme checker, the compressed font and the guide search field |
| `tools/site/demo/check-presets.mjs` | Daily `demo-smoke.yml` schedule | Every preset answers a ranged cross-origin request with the expected kind of content |
| `tools/site/demo/smoke.mjs` | Daily schedule and after every Pages deployment | The deployed page opens on all three profiles, fails when the engine is missing (`--require-engine`) and plays the open-codec WebM preset |

## Content security policies

GitHub Pages cannot send response headers, so each page carries its Content Security Policy in a `meta`
element. `tools/site/scripts/content-security-policy.mjs` adds it to the documentation pages and the
playground when they are built, with a hash for every inline script, so a changed or injected script does
not run. Styles may be inline, because the documentation components and diagrams set `style` attributes.
The website's own pages and the TypeScript reference declare their own policies. The C++ reference and the
conformance dashboard have none yet.

A new external image, font, script or frame on a documentation page is blocked until the policy allows it.
`tools/site/scripts/website-policy.browser.test.mjs` opens every page of the assembled site that carries a
policy and fails on any violation.

The build also writes Open Sans as WOFF2 next to the TrueType file, which stays as the fallback.

## Design token playground

The Pages deployment includes the playground at `/playground/`. It groups the semantic and component
tokens from the shipped taxonomy and applies each valid edit to the live player. Start the sample to
preview captions and use the player's Settings button to open its menu. The error preview requests
a missing sample so the player displays its playback error panel.

Colour fields show the shipped value as `oklch()` and accept `oklch()` or hexadecimal input, for example
`oklch(66.2% 0.187 249.8)`, `oklch(0.662 0.187 249.8 / 50%)` or `#0096ff`. Lightness is a percentage or a number
from 0 to 1, chroma ranges from 0 to 1 and hue is in degrees. The picker beside a field always writes a
hexadecimal sRGB colour. Preview links and exported tokens use the same values. Lightness percentages and
hue angles are rounded to six decimal places. A lightness of 0 or 1 is black or white, so the field drops the
chroma and hue written beside it, as the token generator does.

The contrast table estimates ratios for the current token context in the browser’s sRGB preview. It includes the
contract’s text and focus pairs and the four enabled button states. Text pairs require 4.5:1 and focus indicators
require 3:1. A large-text pair qualifies for 3:1 at 24 logical pixels, or at 18.66 logical pixels with weight 700 or
higher. Where the video shows through, the table takes the lower ratio of a black and a white frame. If an edited
background becomes translucent and the pair names no backdrop, the table marks the contrast as undetermined.

Copy the preview link to share the overrides or use **Reset overrides** to restore the shipped values.
The URL fragment stores the preview's CSS values.

### Export

After editing a token, choose **Download theme folder (ZIP)** in the **Export** section. Extract the ZIP to get
the edited tokens, the other Classic assets and a manifest with a fresh theme identifier. Select the extracted
folder in **Check a theme**, or run `lux-theme check playground-theme` and
`lux-theme pack playground-theme -o playground-theme.lux` to check and package it.

Each export starts at version `0.1.0` with the name **Playground theme**. To publish later versions of the same
theme, keep the identifier from its first manifest and increase the version.

The same edits are available as a patch against the shipped files in
`themes/classic/tokens/`. Apply it from the repository root with `git apply`, regenerate the outputs with
`python3 tools/design/generate_tokens.py` and run `python3 tools/design/check_tokens.py`.

The export keeps the tier rules that the token validator enforces. Semantic tokens alias primitives and
component tokens alias semantic tokens, so each edit adds a primitive under a `playground` group:

- An edited semantic token aliases `playground.<token>.value`.
- An edited component token aliases a new semantic token, `playground.<token>.alias`, which in turn
  aliases `playground.<token>.value`.

The patch changes the base sources only. A Resolver context that replaces the same token keeps its own
value, and a token that a context scales indirectly, such as a density size or a motion duration, stops
following that context after the edit. The validator reports the cases it covers. The page warns when
the contrast table shows a pair below its preview minimum. Run the validator on the exported tokens to check the
lowest ratio across all gamuts and contexts. A shadow of `none` has no DTCG form, so the export reports that
instead of a patch.

An `oklch()` edit is exported as a DTCG OKLCH colour without a `hex` member; a hexadecimal edit is exported as
sRGB with one.

The folder format is defined by
[ADR-0069](../adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md).

### Theme checker

**Check a theme** takes a theme folder or a `.lux` bundle and lists the diagnostics for it. The files stay in the
browser. **Check as an official theme** has the effect of `lux-theme check --strict`.

The checker is a separate WebAssembly module, `lux_theme_check`, built from `web/theme_check_entry.cc` and
`umbra::theme`, so it shares its rules with `lux-theme check` and the player. It loads when the first theme is chosen
and does not add to the player binary. One thing differs from the command: the browser build has no font sanitiser,
so it reports `font_sanitiser_unavailable` for each declared font, leaves the font files unchecked and does not apply
the byte limit on the fonts of an official theme.

The `web_theme_check_wasm_test` test runs every case of the
[theme corpus](../architecture/theme-bundle.md#conformance-corpus) through the module. The Pages workflow builds the
module with the engine. A local build takes it from a WebAssembly build directory, and says that checking is not
available when `--checker` is absent:

```sh
cmake --preset wasm-release
cmake --build --preset wasm-release --target lux_theme_check
node tools/site/playground/build.mjs --output <directory> --checker build/wasm-release/web
```
