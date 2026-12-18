# Web EME bridge

The web build plays protected content through Encrypted Media Extensions. `web/eme_bridge.mjs` holds the browser side:
it finds a key system, attaches `MediaKeys` to the media element, opens key sessions from initialisation data, passes
licence messages to the app and reports key status changes. [Output selection](web-output-selection.md) already sends
encrypted content to the MSE path, because WebCodecs cannot decrypt.

The bridge does not choose the key system order or fetch licences itself. The order comes from
[key-system selection](key-system-selection.md), and the licence exchange from the `requestLicence` callback, which the
player connects to the [licence exchange](drm-licence-exchange.md).

## Requirements

EME is only available in a secure context, so the page must be served over HTTPS or from `localhost`. A page embedded
in an `iframe` also needs the `encrypted-media` permission from the embedding page:

```html
<iframe src="https://player.example/" allow="encrypted-media"></iframe>
```

`Attach()` fails with an `insecure_context` error outside a secure context, and with a `permissions_policy` error when
the permissions policy blocks `encrypted-media` or the browser rejects the request with a `SecurityError`.

## Browser tests

`tools/site/scripts/eme-bridge.browser.test.mjs` runs the bridge in Chromium, Firefox and WebKit with the browser's own
ClearKey key system and a local licence server. It covers the session lifecycle from `Attach()` to `Close()`, with the
key system that `selection` and `onSelection` report, a second key set opening its own session while a repeated key set
reuses the first, and a refused licence request reported as a 5006 `licence_request` error. In Chromium it also checks
that a cross-origin `iframe` without `encrypted-media` fails with a 5002 `permissions_policy` error; Firefox and WebKit
do not enforce that policy. A WebKit build without a ClearKey key system skips the ClearKey cases and says so. CI runs
the test in the web job when WebAssembly conformance runs:

```sh
LUX_BROWSER=chromium node --test tools/site/scripts/eme-bridge.browser.test.mjs
```

## Key systems

`Attach()` tries each key system in the given order with `requestMediaKeySystemAccess` and keeps the first one that the
browser supports. A key system with a server certificate gets it through `setServerCertificate` before the media keys
are attached. FairPlay (`com.apple.fps`) needs a server certificate, so a FairPlay entry without one fails with a
`certificate_required` error. When no key system is supported, `Attach()` fails with `not_supported`.

The entries can be the requests that [key-system selection](key-system-selection.md) builds, as they are: each has a
`keySystem` and its `MediaKeySystemConfiguration` list, highest robustness first. The browser grants the first
configuration it supports, so a `HW_SECURE_ALL` request falls back to a lower level only when
`drm.robustness.allow_lower` added that level to the list.

TV browsers can take seconds to answer `requestMediaKeySystemAccess`, so the page asks only once for each key system and
configuration list. The answer, an access or a refusal, is kept for the lifetime of the page and shared by every bridge
on it, so a second player or a reload of the presentation reuses it.

## Selected configuration

After `Attach()`, `selection` and the `onSelection` callback report what the browser granted, from
`MediaKeySystemAccess.getConfiguration()`:

| Field | Value |
| --- | --- |
| `keySystem` | The key system, such as `com.widevine.alpha`. For PlayReady the name carries the security level, so `com.microsoft.playready.recommendation.3000` means SL3000. |
| `label` | The label of the granted configuration, such as `video:software_decode audio:software_crypto`. |
| `videoRobustness`, `audioRobustness` | The robustness of the first granted video and audio capability, or empty when the key system has no levels. |
| `encryptionScheme` | `cenc` or `cbcs`, or empty when the browser does not report it. |

## Decoding checks

The granted configuration does not say which representations the platform can decode at that robustness. UHD video, for
example, may need hardware-secure decode. `FilterDecodable(candidates)` asks Media Capabilities `decodingInfo` about each
video or audio representation with a `keySystemConfiguration` built from the granted configuration, and returns the
representations that the browser can decode. A representation is kept when the browser has no `decodingInfo`, rejects
the query or is asked before `Attach()`, so a browser that cannot answer plays what it did before, and the engine's own
selection (#121) still applies. Each candidate gives `kind` (`video` or `audio`), `contentType` and the usual Media
Capabilities fields: `width`, `height`, `bitrate` and `framerate` for video, and `channels`, `bitrate` and `samplerate`
for audio.

## Initialisation data

`drm.eme.init_data_source` says where key sessions get their initialisation data:

| Value | Behaviour |
| --- | --- |
| `auto` | Data from the manifest, given through `AddManifestInitData`, is used. `encrypted` events from the media element are used until the manifest gives data, and are ignored after that. |
| `manifest` | Only data from the manifest is used, and the bridge does not listen for `encrypted` events. |
| `media_element` | Only `encrypted` events are used, and `AddManifestInitData` does nothing. |

The bridge opens one session for each set of key IDs. It reads the key IDs from `cenc` initialisation data (version 1
`pssh` boxes) and from `keyids` JSON, so the same keys announced twice, from the manifest and from the media, share a
session. Initialisation data without key IDs is matched by its bytes.

## Licence messages and key status

Each `message` event on a session calls `requestLicence` with the key system, the message type and the message, and
passes the response to `session.update`. A failed request is reported as a `licence_request` error.

On `keystatuseschange`, the bridge reports the status of every key to `onKeyStatuses`. An `expired` key is reported as a
`key_expired` error and an `internal-error` status as a `key_internal_error` error. `output-restricted` is passed on as a
status, so the player can drop the restricted renditions.

## Errors

`EmeError` carries a kind and the Lux error code for it:

| Kind | Code |
| --- | --- |
| `insecure_context`, `permissions_policy`, `not_supported`, `certificate_required` | 5002 `DrmConfigurationUnsupported` |
| `licence_request` | 5006 `DrmLicenseRequestFailed` |
| `session`, `key_internal_error` | 5005 `DrmBackendOperationFailed` |
| `key_expired` | 5009 `DrmKeyExpired` |

## Not yet done

The bridge is not yet connected to the Umbra DRM backend over the WASM bindings, which waits on the EME-shaped key
system API (#235) and the MSE output path (#147). Until then the stats overlay cannot show the selected key system and
robustness, and the representations that `FilterDecodable` drops do not reach the engine's selection (#240). The
ClearKey lifecycle already runs in Chromium, Firefox and WebKit (`tools/site/scripts/eme-bridge.browser.test.mjs`), but
Widevine in branded Chrome and a stream with key rotation are still to do (#239), as are the Edge SL3000 device runs
(#240).
