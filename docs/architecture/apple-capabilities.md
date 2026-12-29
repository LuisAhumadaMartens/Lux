# Apple capability query and display criteria

Part of #206. `penumbra::apple::AppleCapabilityProvider` implements `CapabilityProvider` for the Apple port
([ADR-0045](../adr/0045-render-apple-playback-from-sample-buffers-with-an-avplayer-capability-in-m7.md),
[port contract](port-contract.md)). It answers `QueryDecoding` and `CanChangeType` from VideoToolbox and the audio
session, behind a small `PlatformProbe` interface so that the logic is tested with a fake and the answers come from the
system only in `SystemPlatformProbe`. The library is `penumbra::apple_capability`, and the
[Apple port](apple-sample-buffers.md) answers its capability queries with it.

## Answer

| Field | Apple value |
|-------|-------------|
| `supported` | The codec is one the sample-buffer path can render, no key system or encryption is requested, and any requested HDR format is available (see below). |
| `smooth` | Hardware decoding: true. Software H.264 or HEVC: the luma sample rate is within 1080p at 60 frames per second. Audio: true. |
| `power_efficient` | True when VideoToolbox decodes the stream in hardware. Audio is always true. |
| `preferred_output_mode` | `kTexture` |
| `accepts_fragments` | False. The engine demuxes and the port takes samples. |

Unknown support is `supported = false`. A request with a negative bitrate, size or frame rate is `kInvalidArgument`.
Key systems and encryption schemes are unsupported until the DRM milestone (M9). The MIME type, when present, must name
a container the Umbra demuxers read, as on the desktop.

## Video

1. The codec comes from `StreamInfo::codec` and the RFC 6381 codec string, which must agree when both are present. The
   provider parses `avc1`, `avc3`, `hvc1`, `hev1`, `dvh1`, `dvhe`, `vp09` and `av01`. A Dolby Vision string is HEVC.
2. `PlatformProbe::ProbeDecodeSession` creates a `VTDecompressionSession` from the stream's codec record (`avcC`,
   `hvcC`, `av1C` or `vpcC`) and its size. It first asks for a hardware decoder and, when that fails, for any decoder.
   The result is `kHardware`, `kSoftware` or `kNone`. A session that cannot be created because the decoder is
   unavailable at the moment (`kVTVideoDecoderNotAvailableNowErr`, for example in the background) is `kUnknown`, as is
   a stream without a codec record.
3. For `kUnknown` the provider falls back to a limit table: H.264 profiles 66, 77 and 100 up to level 5.2, HEVC Main
   and Main 10 up to level 6.2, VP9 profiles 0 and 2 up to level 6.2, and AV1 Main up to level index 23.
4. VP9 and AV1 have no software decoder in VideoToolbox, so they are supported only when `VTIsHardwareDecodeSupported`
   is true for the codec. `SystemPlatformProbe` registers the supplemental VP9 decoder first where the OS offers it.

## HDR

A non-empty `hdr_format` is unsupported unless `AVPlayer.eligibleForHDRPlayback` is true. `pq` (also `smpteSt2084` and
`hdr10`) and `hlg` (also `arib-std-b67`) are accepted for HEVC, AV1 and VP9; `dolby-vision` only for HEVC. Any other
value is unsupported, and audio streams never carry an HDR format. HDR output itself is #261.

## Audio

The provider reports support for AAC, MP3, AC-3, E-AC-3, FLAC, Opus, canonical PCM, and ALAC. Vorbis and Theora have
no Core Audio decoder. The channel count of a stream does not affect the answer, because Core Audio downmixes.
`QueryOutput` reports the route's maximum channel
count (`AVAudioSession.maximumOutputNumberOfChannels` on iOS and tvOS; zero on macOS, where the value is unknown) and
HDR eligibility, so the host can decide between passthrough and decoding.

## Caching and invalidation

Answers are cached by request, up to 512 entries, and the output capabilities until the next invalidation. `Invalidate`
marks both as stale and the next query discards them. It takes no lock, so a notification never waits for a decode
session probe, and an answer that was being probed when the output changed is not reused.

The Apple port invalidates through `NotificationObserver::CreateForOutputChanges`, which reports these changes:

| Notification | Platforms |
|--------------|-----------|
| `AVPlayerEligibleForHDRPlaybackDidChangeNotification` | All |
| `AVAudioSessionRouteChangeNotification` | iOS and tvOS |
| `UIScreenModeDidChangeNotification` | iOS and tvOS |

The port releases the observer when it is destroyed. A notification that is already being delivered then does nothing.

## Display criteria on tvOS

`PlanDisplayCriteria` turns a video stream and two settings into the preferred display criteria:

| Setting | Effect |
|---------|--------|
| `playback.display.rate_match` | Any value other than `off` adds the content frame rate. |
| `playback.display.match_dynamic_range` | Adds SDR, HDR10 (transfer 16), HLG (transfer 18) or Dolby Vision. |

With both parts off, or a stream with no frame rate and SDR, there is no plan. `DisplayCriteriaController` talks to a
`DisplayManager`: on play it sets the criteria when the system's `isDisplayCriteriaMatchingEnabled` is true, replaces
them when the plan changes, clears them when matching is off or the plan is empty, and clears them on stop and
destruction. The tvOS implementation, `MakeTvosDisplayManager`, wraps `AVDisplayManager`: it builds an
`AVDisplayCriteria` from the refresh rate and a format description that carries the colour primaries, transfer function
and matrix of the dynamic range. When only the dynamic range is matched, the refresh rate is zero, which means no
preference.

## Adaptive bitrate filtering

The Apple-port test build feeds a mixed H.264 and AV1 DASH manifest to Umbra's
adaptive source using the Apple capability provider. When the platform probe
reports no AV1 hardware decoder, the source delivers H.264 samples and excludes
the AV1 renditions from adaptive bitrate selection.

## Platform capability checks

The Apple port tests on simulators compare the provider's H.264, HEVC, VP9, and AV1 answers with VideoToolbox for
720p requests without a codec record. They also compare HDR eligibility and maximum output channels with
AVFoundation. The test derives its expected hardware and output values at run time because they depend on the
host, simulator runtime, and audio route. Separate fixture tests create decode sessions with codec records.

The first simulator runs on an Apple M5 Max recorded these results. Both the provider and platform APIs agreed.

| Simulator | Runtime | H.264 | HEVC | VP9 | AV1 | HDR eligible | Maximum output channels |
|-----------|---------|-------|------|-----|-----|--------------|-------------------------|
| iPhone 17 Pro | iOS 26.4 | Software | Software | Unsupported | Unsupported | No | 2 |
| iPad Pro 11-inch (M5) | iOS 26.4 | Software | Software | Unsupported | Unsupported | No | 2 |
| iPhone 18 Pro | iOS 27.2 | Software | Software | Unsupported | Unsupported | No | 2 |

To record a new row, run `penumbra_apple_capability_test` with `--gtest_output=xml:capabilities.xml`. The XML
properties for `SystemVideoCapabilityTest` and `ProviderOutputCapabilityMatchesPlatform` contain the
codec and output answers. Record the device model, OS version and, for simulators, the host chip with the report.

## Remaining device checks

- Record capability answers on the reference devices and observe the tvOS `AVDisplayManager` criteria on play and
  stop on the reference Apple TV.
- On-device playback with a mixed-codec manifest awaits the Apple port (#204).
- The passthrough of compressed multichannel audio belongs to the audio path (#205).
