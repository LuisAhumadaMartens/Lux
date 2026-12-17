# DRM licence exchange

[ADR-0047](../adr/0047-shape-drm-like-eme-and-ship-playready-on-edge-and-android-tv.md) gives Lux two ways to answer a
key system's `message` events. In manual mode the app handles the event and calls `update`. In managed mode,
described here, Umbra runs the licence exchange from settings and optional hooks. The implementation is in
`umbra/drm/license_exchange.*` and `umbra/drm/license_wrapping.*`. It is internal to Umbra and is not part of the
installed API.

## Flow

`LicenseExchange::Attach` takes ownership of a `MediaKeySession` message handler. For every licence request or
renewal message it runs one exchange on the control sequence and then calls `Update` on the session with the licence.
A failed exchange is reported through the completion callback of `Attach` and `Update` is not called. `Exchange` runs
the same flow without a session and returns a `LicenseResult`.

1. The request is built from the settings: the key system's `drm.servers.*` URL, the `drm.license.headers` entries and
   the body from `drm.license.body_template`. An empty template posts the raw challenge. `Content-Type` defaults to
   `application/octet-stream` unless a configured header names it.
2. The request hook, when present, receives the request and returns a possibly changed one asynchronously. Use it for
   tokens, URL signing, and body wrapping. A failing hook ends the exchange.
3. The request is a `POST` with the licence request class and high priority. Each attempt has the
   `drm.license.timeout_ms` budget.
4. The response body is passed to the response hook, when present, and then to the `drm.license.response_json_path`
   unwrapping. An empty path uses the body as the licence. A path selects a JSON string that holds the licence in
   standard or URL-safe base64. Numeric segments index arrays.

Individualisation requests are not sent to a licence server. They fail with `DrmConfigurationUnsupported`, and a
missing server URL fails the same way without touching the network.

## Errors and retry

| Outcome | Error | Retried |
|---|---|---|
| HTTP 401 or 403 | `DrmLicenseDenied` | No |
| Other HTTP 4xx, except 408, 425, and 429 | `DrmLicenseRequestFailed`, fatal | No |
| HTTP 408, 425, 429, 5xx, transport failure | `DrmLicenseRequestFailed`, recoverable | Yes |
| Attempt exceeds the timeout | `DrmLicenseTimeout`, recoverable | Yes |
| Response over 1 MiB, bad path, bad base64, failing response hook | `DrmLicenseResponseInvalid` | No |

Retries follow ADR-0018. The attempt budget and the jittered exponential backoff come from `network.retry.*`, so the
total is one attempt plus `network.retry.max_attempts` retries. A `Retry-After` header lengthens a delay but never past
`network.retry.max_backoff_ms`. Error context holds the HTTP status and attempt count only. It never holds the URL,
headers, challenge or licence, in line with the redaction rules in [errors](errors.md).

`ResolveLicenseExchangeConfig` reads these settings from a snapshot. Hooks are not settings and are set on the
configuration by the caller.

## Encrypted events

The MP4 demuxer reports the `pssh` boxes of `moov` and of each `moof` through
`DemuxerOutput::OnProtectionSystemHeaders` before the samples that follow them. `EncryptedEventTracker` keeps those
boxes and raises one `encrypted` event the first time a sample uses a key ID, so a key-rotation stream raises one event
per new key ID. The event carries `cenc` init data made of every box that applies to that key ID: version 0 boxes and
version 1 boxes that list it. Without such a box it carries `keyids` init data, the W3C JSON form with unpadded
base64url key IDs. The tracker keeps at most 64 boxes and 4096 key IDs.

## Tests

`umbra_drm_license_unittests` drives the exchange through a scripted transport and a mock clock, so it covers each
row of the table above and every backoff delay exactly. `penumbra_desktop_license_test` runs the same exchange through
the desktop libcurl transport against a local licence server. The server checks the configured headers, the wrapped
body and the request hook's changes, returns a wrapped licence that the response hook and the JSON path unwrap, and
answers with 403, 400, 502 and 503 statuses, stalls past the timeout or is unreachable, so each failure is checked as
a DRM `MediaError` with its retry behaviour over real HTTP.

## Not yet done

The player attaches the exchange to ClearKey sessions when `drm.servers.org_w3_clearkey` is set; see
[ClearKey](clear-key.md). The key system selection in the player, dispatching `encrypted` events from the player and the
`drm.server_certificates` setting are not part of this component. The same exchange serves them once they exist.
