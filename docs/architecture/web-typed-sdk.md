# Typed web SDK declarations

`web/lux.d.ts` is generated from `web/bindings.json` by `tools/web/generate_bindings.py`. Two parts of it are typed
from other sources of truth, so a misspelt name or a wrongly typed value fails at compile time instead of at run
time.

## Events

`LuxPlayerEventMap` maps every event name to a `CustomEvent` whose `detail` is `LuxEventData` with the event name as
its `type`. The `events` list in `web/bindings.json` must equal the `LuxEventType` values in
`tools/settings/abi/schema.toml` and the `eventNames` table in `web/lux.mjs`; a generator test enforces both.
`addEventListener` and `removeEventListener` on `LuxPlayer` accept only keys of that map, so there is no
string-typed fallback overload.

The track-list events (`audiotrackadd`, `audiotrackremove`, `audiotrackschange` and the `videotrack` and `texttrack`
equivalents) are dispatched on the player. For an audio or video track that was added or removed, `detail.trackId`
holds the track's identifier; it is `undefined` on every other event.

## Tracks and cues

`LuxPlayer.audioTracks` and `videoTracks` return value snapshots (`LuxAudioTrack`, `LuxVideoTrack`). The lists
change when the player dispatches a track-list event, so read them from a listener or after `drainEvents()`.
`selectAudioTrack`, `selectVideoTrack` and `clearVideoTrackSelection` return whether the player accepted the request.

`LuxTextTrack.cues` returns every styled cue as a `LuxStyledCue`, a lossless value with the same fields as the
engine's cue: passing one to `addCue` on another track stores an identical cue. Cue identifiers are `bigint`,
because the engine's 64-bit identifiers do not fit a JavaScript number. `addCue` and `addBitmapCue` accept an
application-chosen `id` or, when it is omitted, let the engine assign a free one; both return the identifier, or
`null` when the track refuses the cue. A value of the wrong type throws a `TypeError`, and an identifier outside 64
unsigned bits a `RangeError`, before the engine is called.
The player owns cue timing and the active list, so `activeCues` remains the plain-text view of what is showing.

## Settings

The settings generator has a `typescript` emitter. It writes `web/generated/settings.d.mts` and
`web/generated/settings.mjs` for the settings available on the `web` platform, from `settings/schema/`. It also writes
the descriptors that drive the [settings panel](web-settings-panel.md). Run
`python3 tools/settings/generate.py` after a schema change and commit the result.

| Schema type | TypeScript type |
| --- | --- |
| `boolean` | `boolean` |
| `integer`, `duration`, `byte_size` | `number`, a safe integer; durations are milliseconds and sizes are bytes |
| `double` | `number`, finite |
| `string` | `string` |
| `enum` | the union of the documented values |
| `string_list` | `readonly string[]`, with no element containing a comma |

`getSetting` and `setSetting` take the key as a type parameter, so the value type follows the key. At run time the
SDK encodes the value to the text form of the C ABI and decodes the result by the kind in `settingKinds`. A value of
the wrong type throws `TypeError` before the module is called. A key outside the generated table is passed through
as text for the native registry to accept or reject, so a newer module can still be driven by an older SDK.

`LuxSettingValues` maps each known key to its value type. Each new web setting extends `LuxSettingKey`.
Use `Partial<LuxSettingValues>` for an application's own overrides so it can supply just the keys it sets.

### Layered settings

A setting resolves from layers ([ADR-0017](../adr/0017-settings-schema-and-configuration.md)): the compiled default, the port
default, the active theme, the app (integrator) value, the user preference and the per-source override. A
[setting that the theme owns](settings-ownership.md#what-the-registry-enforces) takes neither app value while a theme
is attached. The SDK exposes the two layers an app writes:

- `setSetting(key, value)` writes the user layer, as it always has.
- `setAppSetting(key, value)` writes the app layer. It takes effect while the key has no user value.
- `resetUserSetting(key)` clears the user layer, so the latest app value applies again. An explicit user value that
  equals the default is cleared as well, and caption styling then falls back to the lower layers.
- `getSetting(key)` reads the effective value.

A user value masks a later app value until it is reset. The app owns persistence: it stores the user preferences,
replays them with `setSetting` when it creates a player, and calls `resetUserSetting` when the user restores a default.
The engine only receives values. The calls map to `lux_settings_set`, `lux_settings_set_app` and
`lux_settings_reset_user` in the C ABI, so Umbra applies precedence, validation and change notification for every
binding. Output-path preferences follow the effective value after each call.

## Media type support

`LuxPlayer.canPlayType()` returns `""`, `"maybe"` or `"probably"`, the same union as
`HTMLMediaElement.canPlayType()`, as [ADR-0023](../adr/0023-public-api-surface-and-media-error.md) requires of a
member that HTML defines. The C ABI reports the answer as `LUX_CAN_PLAY_TYPE_NONE`, `LUX_CAN_PLAY_TYPE_MAYBE` or
`LUX_CAN_PLAY_TYPE_PROBABLY`, defined by the `LuxCanPlayType` enum in `tools/settings/abi/schema.toml`. The
`canPlayTypeResults` table in `web/lux.mjs` holds one string per value, in order, and a generator test requires the
enum, the table and the signature in `web/bindings.json` to agree. A value the SDK does not know, from a newer
module, reads as `""`.

Earlier declarations gave the return type as `0 | 1 | 2` although the method has always returned the strings, so a
comparison with a number compiled and was always false. Such a comparison no longer compiles. A truthiness test, such
as `if (player.canPlayType(type))`, behaves as before.

## Type tests

`tools/web/types` holds a consumer that must compile and one fixture per misuse that must not compile. The test
`check.test.mjs` runs the pinned TypeScript compiler on each fixture and requires exactly one diagnostic of the
expected code in that fixture. Run `npm ci --ignore-scripts` in that directory first to enable the compiler tests.
The same test command rejects explicit `any` types in `web/lux.d.ts` and reports their file, line, and
column. The CI web job runs these checks on staging and promotion pull requests when `web/`, `tools/web/` or the
settings schema change.

## Installed package

The WebAssembly CI job creates the `web-sdk` artefact with `npm pack`. The tarball uses the provisional
`@lux.cat/player` name and takes its version from the Lux CMake project. The root export provides the
headless SDK. The `/ui` and `/settings-panel` subpaths provide the optional UI modules. Applications
can use `/design-tokens.css` with the player element.

The `/engine/single` and `/engine/threaded` subpaths provide the Emscripten module factories. Serve
each factory with its neighbouring `.wasm` file. The threaded build requires cross-origin isolation.
CI installs the tarball in an empty npm project and compiles a strict TypeScript consumer. In Chromium it
imports every JavaScript entry point from the installed package and plays the progressive MP4 conformance
fixture with each engine in separate checks.

Each packaged engine has a neighbouring `lux_web_bindings.wasm.map`. The Wasm module stores the
relative URL so developer tools can fetch the map on demand. The map retains `sources`, `names` and
`mappings`. It maps Wasm offsets to source files and lines, using `lux://source/` paths for Lux files and
`lux://external/` paths for external headers. Both release variants currently emit an empty `names` array.
The SDK's JavaScript modules ship as authored. Omitting `sourcesContent` keeps the package smaller
([#2318](https://github.com/LuisAhumadaMartens/Lux/issues/2318)).

After building `lux_web_bindings` with both `wasm-release` and `wasm-threaded`, create the tarball with
`node tools/web/pack-sdk.mjs build <output directory>`. To rerun the smoke test, install the locked
TypeScript and Playwright dependencies and set `LUX_WEB_SDK_TARBALL` to the path printed by the pack command:

```sh
node --test tools/site/scripts/web-sdk-package.browser.test.mjs
```

## API reference

The Pages workflow publishes a reference of `web/lux.d.ts` and `web/generated/settings.d.mts` at
`/api/typescript/`. The declarations carry no comments. `tools/site/scripts/build-typescript-api.mjs` reads the
descriptions in [`docs/api/typescript/sdk.md`](../api/typescript/sdk.md), adds them to a temporary copy of the
declarations and renders one static HTML page per exported declaration, with an index, using the TypeScript
compiler API. Event descriptions, C ABI
function summaries and settings descriptions come from the C ABI sidecar and the settings schema. The build fails
for an exported declaration or public member without a description, and for a sidecar heading that no longer matches
a declaration. A description for a member of an inline object type uses the path of its parents, for example
`LuxErrorDetail.cause.truncated`.

To build the reference locally, install the locked site dependencies and run `pnpm run build:typescript-api
<output directory>` in `tools/site`.
