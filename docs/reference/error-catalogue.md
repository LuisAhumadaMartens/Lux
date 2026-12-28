# Error catalogue

Generated from `errors/catalogue.toml` by `tools/errors/generate.py`.
Never renumber, reuse or change the meaning of a released code.
MediaError numbers are metadata for #96, not a mapping implementation.

| Code | Name | Category | Severity | Retryable | MediaError | Canonical | Example |
|------|------|----------|----------|-----------|------------|-----------|---------|
| 1001 | NetworkTimeout | network | recoverable | true | 2 | `Unavailable` | Network request timed out |
| 1002 | NetworkAccessDenied | network | fatal | false | 2 | `PermissionDenied` | Network request denied |
| 1003 | NetworkRequestFailed | network | fatal | false | 2 | `Unavailable` | Network request failed |
| 1004 | NetworkSchemeUnsupported | network | fatal | false | 4 | `Unimplemented` | URL scheme is not supported |
| 1005 | NetworkUrlInvalid | network | fatal | false | 4 | `InvalidArgument` | URL is invalid |
| 1006 | SourceNotFound | network | fatal | false | 4 | `NotFound` | Source does not exist |
| 1007 | SourceAccessDenied | network | fatal | false | 4 | `PermissionDenied` | Source cannot be read with the available permissions |
| 1008 | SourceNotReadable | network | fatal | false | 4 | `InvalidArgument` | Source is not a readable file |
| 1009 | SourceReadFailed | network | recoverable | false | 2 | `Unavailable` | Reading the source failed |
| 1010 | NetworkServerError | network | recoverable | true | 2 | `Unavailable` | Server is temporarily unable to serve the request |
| 1011 | NetworkTlsFailed | network | fatal | false | 2 | `Unavailable` | TLS connection could not be established or verified |
| 1012 | NetworkRedirectRefused | network | fatal | false | 2 | `FailedPrecondition` | Redirect was refused or exceeded the limit |
| 1013 | NetworkRangeUnsatisfiable | network | fatal | false | 2 | `OutOfRange` | Server cannot satisfy the requested byte range |
| 1014 | NetworkTlsPostQuantumRequired | network | fatal | false | 2 | `FailedPrecondition` | TLS peer cannot negotiate the required post-quantum key exchange |
| 2001 | ManifestInvalid | manifest | fatal | false | 4 | `InvalidArgument` | Manifest is invalid |
| 3001 | MediaCorrupt | demux | fatal | false | 3 | `DataLoss` | Media data is corrupt |
| 3002 | SourceTypeUnsupported | demux | fatal | false | 4 | `Unimplemented` | Source type is not supported |
| 4001 | CodecUnsupported | decode | fatal | false | 4 | `Unimplemented` | Codec is unsupported |
| 4002 | DecoderFallback | decode | degraded | false | 3 | `FailedPrecondition` | Decoder requires a fallback |
| 4003 | DecoderInitializationFailed | decode | fatal | false | 3 | `Internal` | Video decoder failed to initialize |
| 4004 | CapabilityChanged | decode | degraded | true | 3 | `Unavailable` | Decoder or output capability changed during playback |
| 5001 | DrmLicenseDenied | drm | fatal | false | 3 | `PermissionDenied` | DRM licence denied |
| 5002 | DrmConfigurationUnsupported | drm | fatal | false | 3 | `FailedPrecondition` | DRM configuration is unsupported |
| 5003 | DrmSessionInvalidState | drm | fatal | false | 3 | `FailedPrecondition` | DRM session operation is invalid in the current state |
| 5004 | DrmBackendFailure | drm | fatal | false | 3 | `Internal` | DRM backend failed without an error detail |
| 5005 | DrmBackendOperationFailed | drm | fatal | false | 3 | `Internal` | DRM backend operation failed |
| 5006 | DrmLicenseRequestFailed | drm | recoverable | true | 2 | `Unavailable` | DRM licence request failed |
| 5007 | DrmLicenseTimeout | drm | recoverable | true | 2 | `Unavailable` | DRM licence request timed out |
| 5008 | DrmLicenseResponseInvalid | drm | fatal | false | 3 | `InvalidArgument` | DRM licence response could not be unwrapped |
| 5009 | DrmKeyExpired | drm | fatal | false | 3 | `FailedPrecondition` | DRM content key expired |
| 6001 | TextInvalid | text | degraded | false | 3 | `InvalidArgument` | Caption data is invalid |
| 6002 | TextFeatureUnsupported | text | degraded | false | 3 | `Unimplemented` | Caption feature is outside the supported subset |
| 7001 | AdsUnavailable | ads | degraded | false | 2 | `Unavailable` | Ad source is unavailable |
| 7002 | AdModelUnavailable | ads | fatal | false | 4 | `FailedPrecondition` | No offered or signalled ad model can be presented |
| 8001 | SettingsInvalid | player | fatal | false | 4 | `InvalidArgument` | Setting value is invalid |
| 8002 | PlayerCancelled | player | recoverable | false | 1 | `Cancelled` | Player operation cancelled |
| 8003 | PlayerInternal | player | fatal | false | 3 | `Internal` | Player invariant failed |
| 8004 | LiveBehindWindow | player | degraded | false | 2 | `OutOfRange` | Playback fell behind the live window |
| 8005 | PlaybackPathUnavailable | player | fatal | false | 4 | `FailedPrecondition` | Requested playback path cannot play this source |
| 8006 | UrlPlayerApiGap | player | degraded | false | 4 | `Unimplemented` | Member is not available on the URL-player path |

## Notes

### 3001 MediaCorrupt

A progressive file that stops part way through, or whose tail is damaged,
raises this code once with severity `degraded` when at least one complete
sample comes before the cut or the damage. The application receives it as a
`warning` event and playback ends with `ended`. The context gives
`playable_duration_ms`, the end of the last complete sample, and, when the
file states a duration, `original_duration_ms`. The duration and the
`seekable` range end at the playable end. A seek past the playable end lands
at the last playable position, and once the cut is known no read goes past it.
Before the cut is known, a seek whose access point starts past the size that
the source reports starts from the last access point inside it. When the cut is found only during that seek, the seek
ends at the last playable position with this warning instead of an error.
The code stays `fatal` when no sample is complete
and when a transfer stops short of the size that the source reported. Lux
does not supply the text shown to the viewer: the theme decides whether and
how the warning appears.
