# Settings: drm

> **Generated file. Do not edit.** This page is generated from `settings/schema/*.toml` by `tools/settings/generate.py`. Change the schema and run `python3 tools/settings/generate.py`; hand edits are overwritten and fail the drift check.

17 settings in the `drm` namespace. See the [settings reference index](README.md).

<a id="drm.clearkey.keys"></a>

## `drm.clearkey.keys`

Local `org.w3.clearkey` keys for testing, one `&lt;key ID&gt;:&lt;key&gt;` entry each, both written as 32 hexadecimal digits. When set, the player decrypts `cenc` and `cbcs` samples with these keys before they reach the decoder, without a licence request. A malformed entry, or a sample whose key ID is not listed, stops playback with a DRM error. Keys are never logged. The empty default decrypts nothing.

| Field | Value |
|-------|-------|
| Type | `string_list` |
| Default | `[]` |
| Platforms | Linux, macOS, Windows |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="drm.distinctive_identifier"></a>

## `drm.distinctive_identifier`

Whether the key system may use a distinctive identifier for the device or origin.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"optional"` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

| Value | Meaning |
|-------|---------|
| `optional` | The key system may use a distinctive identifier if needed. |
| `required` | Require a distinctive identifier. |
| `not_allowed` | Forbid distinctive identifiers. |

<a id="drm.eme.init_data_source"></a>

## `drm.eme.init_data_source`

Where the web build's EME bridge takes the initialisation data for its key sessions.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"auto"` |
| Platforms | Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

| Value | Meaning |
|-------|---------|
| `auto` | Use initialisation data from the manifest when it has any, and the media element's `encrypted` events otherwise. |
| `manifest` | Use only initialisation data from the manifest and ignore `encrypted` events. |
| `media_element` | Use only the media element's `encrypted` events and ignore initialisation data from the manifest. |

<a id="drm.hdcp.minimum_version"></a>

## `drm.hdcp.minimum_version`

Minimum HDCP output protection version required for encrypted playback. The default `none` imposes no HDCP requirement.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"none"` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

| Value | Meaning |
|-------|---------|
| `none` | No HDCP version requirement. |
| `hdcp_1_0` | Require HDCP 1.0 or higher. |
| `hdcp_1_1` | Require HDCP 1.1 or higher. |
| `hdcp_1_2` | Require HDCP 1.2 or higher. |
| `hdcp_1_3` | Require HDCP 1.3 or higher. |
| `hdcp_1_4` | Require HDCP 1.4 or higher. |
| `hdcp_2_0` | Require HDCP 2.0 or higher. |
| `hdcp_2_1` | Require HDCP 2.1 or higher. |
| `hdcp_2_2` | Require HDCP 2.2 or higher. |
| `hdcp_2_3` | Require HDCP 2.3 or higher. |

<a id="drm.key_system.preference"></a>

## `drm.key_system.preference`

Key systems to try first, in order, such as `com.widevine.alpha`, before the order in which the manifest lists them. A key system the manifest does not name is skipped, unless the manifest names none. The empty default uses the manifest order.

| Field | Value |
|-------|-------|
| Type | `string_list` |
| Default | `[]` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="drm.license.body_template"></a>

## `drm.license.body_template`

Template for the managed licence request body. `{challenge_base64}` is replaced with the base64 of the key system's challenge, and `{challenge_base64url}` with its unpadded URL-safe form. An empty value posts the raw challenge.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `""` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="drm.license.headers"></a>

## `drm.license.headers`

Extra HTTP headers sent with every managed licence request, one `Name: value` entry each. Entries without a colon are ignored and the `Content-Type` default of `application/octet-stream` can be replaced by naming it here. The empty default sends no extra headers.

| Field | Value |
|-------|-------|
| Type | `string_list` |
| Default | `[]` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="drm.license.response_json_path"></a>

## `drm.license.response_json_path`

Dot-separated path to the base64 licence inside a JSON licence response, for example `data.license`. Numeric segments index arrays. An empty value treats the whole response body as the licence.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `""` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="drm.license.timeout_ms"></a>

## `drm.license.timeout_ms`

Time allowed for one managed licence request attempt, including the response. Retries follow the `network.retry.*` budget.

| Field | Value |
|-------|-------|
| Type | `duration` |
| Default | `10000` |
| Range | `1000` to `120000` |
| Unit | `ms` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="drm.persistent_state"></a>

## `drm.persistent_state`

Whether the key system may persist state across sessions. Persistent licences are out of scope before offline playback.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"optional"` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

| Value | Meaning |
|-------|---------|
| `optional` | The key system may persist state if needed. |
| `required` | Require persistent state support. |
| `not_allowed` | Forbid persistent state. |

<a id="drm.robustness.allow_lower"></a>

## `drm.robustness.allow_lower`

Whether a key system that cannot grant the requested robustness may be offered each lower level in turn, down to software decryption. The default is off, so a secure stream never falls back to a weaker level unless the app asks for it (ADR-0029).

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="drm.robustness.audio"></a>

## `drm.robustness.audio`

Portable audio robustness level requested from the key system: `software_crypto`, `software_decode`, `hardware_crypto`, `hardware_decode` or `hardware_all`. Each key system maps it to its own robustness string or key-system name, and the Widevine strings such as `HW_SECURE_ALL` are accepted too. FairPlay and ClearKey have no levels and ignore it. An empty or unknown value uses the key system's default robustness. A lower level is offered only when `drm.robustness.allow_lower` is on.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `""` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="drm.robustness.video"></a>

## `drm.robustness.video`

Portable video robustness level requested from the key system: `software_crypto`, `software_decode`, `hardware_crypto`, `hardware_decode` or `hardware_all`. Each key system maps it to its own robustness string or key-system name, and the Widevine strings such as `HW_SECURE_ALL` are accepted too. FairPlay and ClearKey have no levels and ignore it. An empty or unknown value uses the key system's default robustness. A lower level is offered only when `drm.robustness.allow_lower` is on.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `""` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="drm.servers.com_apple_fps"></a>

## `drm.servers.com_apple_fps`

Licence server URL for the FairPlay Streaming key system (`com.apple.fps`). An empty value uses a configured request hook or manual session handling.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `""` |
| Platforms | iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="drm.servers.com_microsoft_playready"></a>

## `drm.servers.com_microsoft_playready`

Licence server URL for the PlayReady key system (`com.microsoft.playready`). An empty value falls back to the PlayReady Object licence URL header or a configured request hook.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `""` |
| Platforms | Android, Google TV, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="drm.servers.com_widevine_alpha"></a>

## `drm.servers.com_widevine_alpha`

Licence server URL for the Widevine key system (`com.widevine.alpha`). An empty value uses a configured request hook or manual session handling.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `""` |
| Platforms | Android, Google TV, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="drm.servers.org_w3_clearkey"></a>

## `drm.servers.org_w3_clearkey`

Licence server URL for the ClearKey key system (`org.w3.clearkey`). An empty value uses a configured request hook or manual session handling.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `""` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
