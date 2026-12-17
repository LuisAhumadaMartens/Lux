# Key-system selection

[ADR-0047](../adr/0047-shape-drm-like-eme-and-ship-playready-on-edge-and-android-tv.md) shapes Lux DRM like EME. Before
a protected presentation can play, the port asks the platform for one key system with a list of
`MediaKeySystemConfiguration` dictionaries, as `requestMediaKeySystemAccess` does. Umbra builds that list from the
presentation and the settings, so every port asks in the same order and with the same robustness. The implementation is
in `umbra/drm/key_system_selection.*`. It is internal to Umbra and is not part of the installed API.

## Key systems and order

A switching set is protected when the manifest gives it protection information. Each protected video and audio set adds
its key systems from the system IDs in the manifest:

| System ID | Key system |
| --- | --- |
| `edef8ba9-79d6-4ace-a3c8-27dcd51d21ed` | `com.widevine.alpha` |
| `9a04f079-9840-4286-ab92-e65be0885f95` | `com.microsoft.playready.recommendation` |
| `94ce86fb-07ff-4f43-adb8-93d2fa968ca2` | `com.apple.fps` |
| `e2719d58-a985-b3c9-781a-b030af78d30e` | `org.w3.clearkey` |
| `1077efec-c0b2-4d02-ace3-3c1e52e2fb4b` | `org.w3.clearkey` |

An HLS key with an `skd://` URI adds FairPlay. Unknown system IDs are ignored.

`BuildKeySystemRequests` returns one request per key system. The key systems named in `drm.key_system.preference` come
first, in the order of that setting, and then the others in the order in which the manifest lists them. A preferred key
system that the manifest does not name is skipped. When the manifest names no system ID at all, the preference list is
used as it is, so an app can still play content whose manifest leaves the DRM out. Any PlayReady name in the preference
list matches the PlayReady system ID.

## Capabilities

Each request carries one video capability and one audio capability for every track of a protected set that the key
system applies to. The content type is the DASH `mimeType`, or `video/mp4` and `audio/mp4`, with the RFC 6381 codecs
parameter. The encryption scheme is `cenc` or `cbcs`. A clear audio set adds no audio capability, so the platform does
not reject a configuration for audio it never decrypts.

The init data types are `cenc` for Widevine and PlayReady, `cenc` and `keyids` for ClearKey, and `sinf` and `skd` for
FairPlay. WebM content also adds `webm`. Session types are `temporary`. `drm.persistent_state` and
`drm.distinctive_identifier` set the two requirements as `optional`, `required` or `not-allowed`.

## Robustness

`drm.robustness.video` and `drm.robustness.audio` take one Lux level each. The Widevine strings, such as
`HW_SECURE_ALL`, are accepted as the matching level. An empty or unknown value means `none`. Every key system maps the
level in its own way:

| Lux level | Widevine | PlayReady | FairPlay and ClearKey |
| --- | --- | --- | --- |
| `none` | empty | `com.microsoft.playready.recommendation` | empty |
| `software_crypto` | `SW_SECURE_CRYPTO` | `com.microsoft.playready.recommendation` | empty |
| `software_decode` | `SW_SECURE_DECODE` | `com.microsoft.playready.recommendation` | empty |
| `hardware_crypto` | `HW_SECURE_CRYPTO` | `com.microsoft.playready.recommendation.3000` | empty |
| `hardware_decode` | `HW_SECURE_DECODE` | `com.microsoft.playready.recommendation.3000` | empty |
| `hardware_all` | `HW_SECURE_ALL` | `com.microsoft.playready.recommendation.3000` | empty |

PlayReady carries the security level in the key-system name, SL3000 for the hardware levels and SL2000 otherwise.
FairPlay and ClearKey have no robustness levels.

[ADR-0029](../adr/0029-decoder-selection-and-fallback.md) uses a lower robustness level only when the app's key-system
configuration asks for it. `drm.robustness.allow_lower` is that request and defaults to `false`. When it is `false`,
each key system gets one configuration at the requested level. When it is `true`, Widevine gets one configuration per
level from the requested one down to `software_crypto`, in that order, and PlayReady asks for SL3000 first and then
for SL2000. The platform picks the first configuration it supports, so the highest level the device offers wins.
Whether the licence allows the lower level stays with the licence server.

## Golden tests

`test/umbra/drm/key_system_selection_test.cc` parses the manifests in `test/umbra/drm/fixtures/` and compares the
requests with the `*.golden.json` files beside them. The cases cover multi-DRM content with the defaults, hardware
robustness with and without `allow_lower`, `cbcs` video with clear audio, ClearKey in WebM, and a manifest without
system IDs.

## Not yet covered

The [web EME bridge](web-eme.md) takes these requests as they are, caches the access per page, reports the granted key
system and robustness, and filters representations with Media Capabilities `decodingInfo`. Its tests use the golden
files above as the requests. Connecting the bridge to the engine, so that the stats overlay shows the selection and the
filtered representations reach the engine's selection, waits on the EME-shaped key system API (#235).
