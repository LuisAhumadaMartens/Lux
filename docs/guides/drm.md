# DRM and encrypted streams

Lux handles two kinds of protected stream. An HLS stream encrypted with `AES-128` or `SAMPLE-AES` needs a key that a
playlist names, and Lux fetches the key and decrypts the media itself. A stream protected by a key system, such as
Widevine, PlayReady, FairPlay or ClearKey, needs a licence from a licence server. Lux shapes that second path like
Encrypted Media Extensions (EME), as [ADR-0005](../adr/0005-drm-scope.md) and
[ADR-0047](../adr/0047-shape-drm-like-eme-and-ship-playready-on-edge-and-android-tv.md) decide. This guide shows
what works today, how to configure it and what is still to come. The
[settings reference](../reference/settings/README.md) is the source of truth for every default quoted here.

## What works today

| Platform | Key systems and encryption |
|---|---|
| Desktop | ClearKey with `cenc` and `cbcs` samples, from keys you supply. HLS `AES-128`, and `SAMPLE-AES` in MPEG-TS, packed audio and fragmented MP4, also in low-latency parts |
| Web | The EME bridge in `web/eme_bridge.mjs` runs the browser side. It is not connected to the engine yet, so encrypted web playback is still to come |
| Android and Google TV | Widevine and PlayReady, planned for milestone M9 |
| iOS, iPadOS and tvOS | FairPlay, planned for milestone M9 |

Commercial key systems are closed, so Lux never decrypts their content itself. It routes initialisation data, licence
messages and key status between the stream and the platform's own key system. Widevine L1 and FairPlay behaviour
can only be checked on real devices and with the vendor's credentials.

Lux never logs a key, a challenge or a licence, and an error carries only an HTTP status and an attempt count.

## Play an encrypted HLS stream

An HLS playlist with `EXT-X-KEY` and `METHOD=AES-128` plays with no setting at all. Lux fetches the key, which must
use `KEYFORMAT="identity"` and hold exactly 16 bytes, and decrypts each segment. `SAMPLE-AES` in MPEG-TS plays the same
way: the fetcher hands the key and the segment's initialisation vector to the transport stream demuxer, which decrypts
each elementary stream before it parses it. A stream that needs a key it cannot fetch, a port without a cipher or a
failed decryption stops playback with an error.

Packed audio (AAC, AC-3 and Enhanced AC-3) plays the same way. In fragmented MP4, `SAMPLE-AES` is decrypted as `cbcs`
and `SAMPLE-AES-CTR` as `cenc`. Low-latency HLS keeps its low latency with all of these: each part is decrypted with the
key that was active when the playlist listed it, including a key that changes in the middle of a segment.

## Play ClearKey content on the desktop

`drm.clearkey.keys` lists local `org.w3.clearkey` keys, one `<key ID>:<key>` entry each, both as 32 hexadecimal digits.
When it is set, the player decrypts `cenc` and `cbcs` samples with these keys before they reach the decoder, without a
licence request:

```sh
lux-cli --set drm.clearkey.keys=00112233445566778899aabbccddeeff:ffeeddccbbaa99887766554433221100 clear-key.mpd
```

The setting is a comma-separated list on the command line and applies at the next load. A malformed entry, or a sample
whose key ID is not listed, stops playback with a DRM error. The empty default decrypts nothing. Use the setting for
tests and demonstrations; it is not a way to protect content.

To fetch the keys from a licence server instead, leave the setting empty and set the server, as
[Fetch licences](#fetch-licences) shows.

## Choose a key system

Before a protected presentation plays, the port asks the platform for one key system with a list of configurations, as
`requestMediaKeySystemAccess` does. Lux builds that list from the manifest and the settings, so every port asks in the
same order with the same robustness. [Key-system selection](../architecture/key-system-selection.md) has the full
rules.

| Setting | Default | Meaning |
|---|---|---|
| `drm.key_system.preference` | empty | Key systems to try first, in order, such as `com.widevine.alpha`. A key system the manifest does not name is skipped, unless the manifest names none |
| `drm.robustness.video`, `drm.robustness.audio` | empty | One of `software_crypto`, `software_decode`, `hardware_crypto`, `hardware_decode` or `hardware_all`. The Widevine strings, such as `HW_SECURE_ALL`, are accepted too |
| `drm.robustness.allow_lower` | false | Offer each lower level in turn, down to software decryption, when the device cannot grant the one you asked for |
| `drm.hdcp.minimum_version` | `none` | Require an HDCP version for output |
| `drm.persistent_state` | `optional` | `optional`, `required` or `not_allowed` |
| `drm.distinctive_identifier` | `optional` | `optional`, `required` or `not_allowed` |

The manifest's system IDs pick the key systems: Widevine, PlayReady, FairPlay (also from an HLS `skd://` key) and
ClearKey. Unknown IDs are ignored. By default a secure stream never falls back to a weaker robustness level. Turn on
`drm.robustness.allow_lower` only when your licence allows it, because the licence server still decides whether a
lower level may play.

## Fetch licences

Lux answers a key system's licence messages in one of two ways. In manual mode your app handles each `message` event and
passes the licence back, as it would with EME. In managed mode Lux runs the exchange from settings, with optional
hooks for what a setting cannot express. [DRM licence exchange](../architecture/drm-licence-exchange.md) describes the
flow.

| Setting | Default | Meaning |
|---|---|---|
| `drm.servers.com_widevine_alpha` | empty | Licence server for Widevine |
| `drm.servers.com_microsoft_playready` | empty | Licence server for PlayReady; empty falls back to the licence URL in the PlayReady Object |
| `drm.servers.com_apple_fps` | empty | Licence server for FairPlay |
| `drm.servers.org_w3_clearkey` | empty | Licence server for ClearKey |
| `drm.license.headers` | empty | Extra `Name: value` headers on every request. Naming `Content-Type` replaces `application/octet-stream` |
| `drm.license.body_template` | empty | Request body, with `{challenge_base64}` or `{challenge_base64url}` in place of the challenge. Empty posts the raw challenge |
| `drm.license.response_json_path` | empty | Dot-separated path to the base64 licence in a JSON response, such as `data.license`. Empty uses the whole body |
| `drm.license.timeout_ms` | 10000 | Time for one request attempt, from 1000 to 120000 |

A request hook can add a token, sign the URL or wrap the body; a response hook can unwrap a licence that a path cannot
reach. A key system with an empty server setting uses a hook or manual handling. Retries follow the `network.retry.*`
budget.

| Outcome | Error | Retried |
|---|---|---|
| HTTP 401 or 403 | 5001 `DrmLicenseDenied` | No |
| Other HTTP 4xx, except 408, 425 and 429 | 5006 `DrmLicenseRequestFailed`, fatal | No |
| HTTP 408, 425, 429, 5xx or a transport failure | 5006 `DrmLicenseRequestFailed`, recoverable | Yes |
| An attempt that exceeds the timeout | 5007 `DrmLicenseTimeout` | Yes |
| A response over 1 MiB, a bad path or bad base64 | 5008 `DrmLicenseResponseInvalid` | No |

Requests to individualise a device are not sent to a licence server, and a key system without a server URL fails with
5002 `DrmConfigurationUnsupported` without touching the network. The player uses the managed exchange for ClearKey: set
`drm.servers.org_w3_clearkey` and leave `drm.clearkey.keys` empty, and each new key ID in the stream is requested once,
with playback of that track waiting for the licence. The platform key systems use it once they arrive.

## Follow DRM sessions

The player reports each licence session through two events, named as in
[ADR-0047](../adr/0047-shape-drm-like-eme-and-ship-playready-on-edge-and-android-tv.md). Both carry the key system, the
session identifier and every key of the session with its status.

| Event | When |
|---|---|
| `keystatuschange` | The key statuses of a session changed, as the EME `keystatuseschange` event |
| `drmsessionupdate` | A session accepted a licence. A refused licence fails playback instead |

Key statuses use the EME names: `usable`, `expired`, `released`, `output-restricted`, `output-downscaled`,
`status-pending` and `internal-error`. In C++ the events are `KeyStatusChangeEvent` and `DrmSessionUpdateEvent`. The C
ABI queues `LUX_EVENT_KEYSTATUSCHANGE` and `LUX_EVENT_DRMSESSIONUPDATE` with the session as JSON entry detail, and
JavaScript puts `keySystem`, `sessionId` and `keyStatuses` on the event detail. Swift delivers the events without the
session. The local keys of `drm.clearkey.keys` open no session and report no events.

```js
player.addEventListener("keystatuschange", (event) => {
  for (const { keyId, status } of event.detail.keyStatuses) {
    console.log(event.detail.sessionId, keyId, status);
  }
});
```

## DRM on the web

The browser plays protected content through EME, and `web/eme_bridge.mjs` is the browser half.
[Web EME bridge](../architecture/web-eme.md) has the details; these points matter to a page.

- EME needs a secure context, so serve the page over HTTPS or from `localhost`.
- A page inside an `iframe` needs the permission from the embedding page:

  ```html
  <iframe src="https://player.example/" allow="encrypted-media"></iframe>
  ```

- FairPlay needs a server certificate; without one the bridge fails with `certificate_required`.
- `drm.eme.init_data_source` chooses where key sessions take their initialisation data: `auto` uses the manifest and falls
  back to the media element's `encrypted` events, `manifest` and `media_element` use one source only.
- The page asks the browser once for each key system and configuration list, and `selection` reports the key system and
  robustness that were granted. On Edge, `com.microsoft.playready.recommendation.3000` means SL3000.
- An `output-restricted` key status reaches the player as a status, so it can drop the restricted renditions. An
  expired key is a fatal 5009 `DrmKeyExpired`.

The WebCodecs path cannot decrypt, so protected content takes the MSE path, as
[web output selection](../architecture/web-output-selection.md) describes.

## Troubleshoot

- Read the error code first. The 5xxx codes in the [error catalogue](../reference/error-catalogue.md) separate a denied
  licence, an unsupported configuration, a failed backend and an expired key. The
  [troubleshooting guide](troubleshooting.md) shows how to turn on logs and record evidence without leaking a secret.
- 5002 on the web usually means an insecure page, a blocked `encrypted-media` permission or a key system the browser
  does not have.
- A DRM error after you set `drm.clearkey.keys` means a malformed entry, or a key ID that the stream uses and the list
  lacks.

## What is still to come

- Widevine and PlayReady on Android and Google TV, and FairPlay on Apple platforms (milestone M9).
- The EME bridge connected to the engine, and the managed licence exchange connected to the player
  ([#235](https://github.com/LuisAhumadaMartens/lux/issues/235) and
  [#239](https://github.com/LuisAhumadaMartens/lux/issues/239)).
- Offline playback and persistent licences, which are out of scope before offline playback exists.
