# URL-player emulation

Generated from `umbra/player/url_player_emulation.toml` by `tools/url_player_emulation/generate.py`.
Never edit this page by hand ([ADR-0022](../adr/0022-documentation-site-and-api-reference.md)).

A session on the URL-player path ([ADR-0045](../adr/0045-render-apple-playback-from-sample-buffers-with-an-avplayer-capability-in-m7.md), [URL player](../architecture/url-player.md)) hands the stream URL to the platform's own player, `AVPlayer` on Apple platforms. This page lists what each implemented member of the [HTMLMediaElement-shaped API](html-media-element-conformance.md) does on that path. The generator fails when an implemented conformance row has no row here, so the table cannot drift from the API.

Of 94 implemented members, 63 behave as on the pipeline path, 28 are emulated with the deviation in the Notes column and 3 cannot be honoured.

- **full**: the member behaves as on the pipeline path.
- **emulated**: the member works with the stated deviation.
- **API gap**: the member cannot be honoured. The call fails and a `warning` event carries the `UrlPlayerApiGap` error ([error catalogue](error-catalogue.md)), whose context names the member and the gap. Playback continues.

A member can also carry a conditional gap: one that applies only on a port that does not declare a feature, or only for some values.

## Attributes

| Name | Support | Gaps | Notes |
|------|---------|------|-------|
| `src` | full | - |  |
| `networkState` | full | - |  |
| `paused` | full | - |  |
| `ended` | full | - |  |
| `autoplay` | full | - |  |
| `loop` | full | - |  |
| `currentTime` | full | - | Read from the URL player's clock. Setting it seeks accurately. |
| `seeking` | full | - |  |
| `duration` | full | - | From the platform's timeline; a live stream reports positive infinity. |
| `buffered` | emulated | - | The platform's loaded range that holds the playhead, not Umbra's sample store. |
| `seekable` | emulated | - | The platform's seekable range. |
| `readyState` | emulated | - | `HAVE_METADATA` follows the first media description, `HAVE_ENOUGH_DATA` follows `kReady` and `HAVE_CURRENT_DATA` follows `kStarved`. `HAVE_FUTURE_DATA` is never reported, because the platform does not say how far ahead it can play. |
| `preload` | emulated | - | `none` and `metadata` hold the rate at zero until playback is requested. The platform decides how much it loads. |
| `playbackRate` | full | `playback_rate_range` (by value) | A rate outside the range the port declares is an API gap. |
| `defaultPlaybackRate` | full | - |  |
| `preservesPitch` | full | `preserves_pitch_off` (without `pitch_control`) | Turning it off needs the `pitch_control` feature; without it the pitch is always preserved. |
| `volume` | full | - |  |
| `muted` | full | - |  |
| `error` | full | - | Port errors map through the shared catalogue. Network and source failures arrive as port errors, because the platform fetches the media. |
| `textTracks` | emulated | `select_text_track` (without `text_selection`) | In-stream tracks are listed from the platform and rendered by it, and their cues are not exposed. Changing their mode needs the `text_selection` feature. |
| `audioTracks` | emulated | - | Listed from the platform's audio options, without codec or bitrate. |
| `videoTracks` | emulated | - | One entry for the stream. The platform does not expose its renditions. |

## Methods

| Name | Support | Gaps | Notes |
|------|---------|------|-------|
| `load` | full | - |  |
| `canPlayType` | full | - | Answers for the pipeline path. The path is chosen when a source loads. |
| `play` | full | - |  |
| `pause` | full | - |  |
| `fastSeek` | emulated | - | The platform chooses the access point, or seeks accurately when the port lacks the `fast_seek` feature. `playback.seek.fast_mode_snap` is not honoured. |
| `getStartDate` | emulated | - | One wall-clock anchor from the platform, with the `wall_clock` feature. No date without it. |
| `addTextTrack` | emulated | - | Umbra holds and renders the cues against the URL player's clock. They are not shown on an external display. |
| `addTextTrackFromUrl` | emulated | - | Umbra fetches, parses and renders the track against the URL player's clock. It is not shown on an external display. |

## Events

| Name | Support | Gaps | Notes |
|------|---------|------|-------|
| `loadstart` | full | - |  |
| `progress` | emulated | - | Fired when the platform's loaded range grows, not on network activity. |
| `suspend` | emulated | - | Fired when the platform's loaded range stops growing while the playhead is buffered. |
| `abort` | full | - |  |
| `error` | full | - |  |
| `emptied` | full | - |  |
| `stalled` | emulated | - | Fired when the platform's loaded range stops growing while the player is starved. |
| `loadedmetadata` | full | - |  |
| `loadeddata` | emulated | - | Follows the first `kReady`, together with `canplay` and `canplaythrough` in HTML order. |
| `canplay` | emulated | - | Follows `kReady`; the platform does not distinguish it from `canplaythrough`. |
| `canplaythrough` | emulated | - | Follows `kReady`; the platform does not distinguish it from `canplay`. |
| `playing` | full | - |  |
| `waiting` | full | - |  |
| `seeking` | full | - |  |
| `seeked` | full | - |  |
| `ended` | full | - |  |
| `durationchange` | full | - |  |
| `timeupdate` | full | - |  |
| `play` | full | - |  |
| `pause` | full | - |  |
| `ratechange` | full | - |  |
| `resize` | emulated | - | Fired when the video size in the media description changes, which follows the platform's rendition switches. |
| `volumechange` | full | - |  |
| `addtrack` | full | - |  |
| `removetrack` | full | - |  |
| `change` | full | - |  |

## Extensions

| Name | Support | Gaps | Notes |
|------|---------|------|-------|
| `removeTextTrack` | full | - | Only tracks that the application added can be removed, and Umbra holds those itself. |
| `addTimedMetadataListener` | emulated | - | Listeners are accepted but receive nothing, because the platform player demuxes the media and Umbra does not see its emsg boxes or ID3 tags. |
| `addAdRestrictionListener` | full | - | Umbra keeps the break table and checks seeks and rates against it; the URL player is not involved. |
| `skipAdBreak` | full | - | Umbra keeps the break table and seeks the URL player to the end of the break. |
| `DateAt` | emulated | - | One wall-clock anchor from the platform, with the `wall_clock` feature. No date without it. |
| `seekToLive` | emulated | - | Seeks to the end of the platform's seekable range. The platform holds its own latency. |
| `contentTime` | full | - | Umbra maps the URL player's currentTime through the stitched break table, as on the pipeline path. |
| `seekToContentTime` | full | - | Umbra maps the content time through the stitched break table and seeks the URL player to the stream time. |
| `setStitchedAdBreaks` | full | - | Umbra keeps the break table; the URL player is not involved. |
| `setServerGuidedAdBreaks` | full | - | Umbra keeps the break table and maps the URL player's time through it; the URL player is not involved. |
| `setClientSideAdBreaks` | full | - | Umbra keeps the break table; the URL player is not involved. |
| `reportClientSideAdBreak` | full | - | Umbra keeps the reported break; the URL player is not involved. |
| `endClientSideAdBreak` | full | - | Umbra clears the reported break; the URL player is not involved. |
| `setVideoOutput` | full | - | Umbra hands the window to the port, which applies it to a URL player as to any other. |
| `setAdTimeMapping` | full | - | Umbra asks the provider's mapping; the URL player is not involved. |
| `adBreaks` | full | - | Umbra keeps the break table; the URL player is not involved. |
| `currentAdBreak` | full | - | Umbra maps the URL player's currentTime through the stitched break table, as on the pipeline path. |
| `currentAdBreakTime` | full | - | Umbra maps the URL player's currentTime through the stitched break table, as on the pipeline path. |
| `isAtLiveEdge` | emulated | - | Compared with the end of the platform's seekable range. |
| `liveLatency` | emulated | - | The distance from the playhead to the end of the platform's seekable range. |
| `targetLatency` | emulated | - | No value. The platform holds its own latency and the `live.*` settings are not honoured. |
| `liveedgechange` | emulated | - | Follows the emulated `isAtLiveEdge`. |
| `keystatuschange` | API gap | `key_status_change` (always) | The platform player runs its own DRM sessions. |
| `drmsessionupdate` | API gap | `drm_session_update` (always) | The platform player runs its own DRM sessions. |
| `SelectAudioTrack` | full | `select_audio_track` (without `audio_selection`) | Needs the `audio_selection` feature. |
| `SelectVideoTrack` | API gap | `select_video_track` (always) | The platform player owns adaptation. |
| `ClearVideoTrackSelection` | full | - | Selection is always automatic. |
| `Player::Create` | full | - |  |
| `Player::DispatchEvents` | full | - |  |
| `MediaError.detail` | full | - |  |
| `AddEventListener` | full | - |  |
| `Subscription` | full | - |  |
| `warning` | full | - | API gaps arrive as warnings with `UrlPlayerApiGap`. |
| `MediaError.category` | full | - |  |
| `MediaError.platformCode` | full | - |  |
| `MediaError.httpStatus` | emulated | - | Present only when the platform reports the status. |
| `stats` | emulated | - | The clock, dropped frames and output conditions come from the URL player's snapshot. Decoded frames, bandwidth estimates and rendition history are absent. |
| `settings` | emulated | `unhonoured_setting` (by value) | Settings that steer Umbra's own pipeline are not honoured; each is an API gap when it is explicitly set. |

## API gaps

| Gap | Member | Applies | Description | Tests |
|-----|--------|---------|-------------|-------|
| `select_video_track` | `SelectVideoTrack` | Always | Manual rendition selection. The platform player owns adaptation, and a video ceiling is the only limit it accepts. | `UrlPlayerEmulationTest.AnUnconditionalGapIsAGapOnEveryPort` |
| `select_audio_track` | `SelectAudioTrack` | Without `audio_selection` | Selecting an audio track on a port that cannot select one. | `UrlPlayerEmulationTest.AFeatureGapFollowsTheDeclaredFeature` |
| `select_text_track` | `textTracks` | Without `text_selection` | Changing the mode of an in-stream text track on a port that cannot select one. | `UrlPlayerEmulationTest.AFeatureGapFollowsTheDeclaredFeature` |
| `preserves_pitch_off` | `preservesPitch` | Without `pitch_control` | Turning pitch preservation off on a port that always preserves pitch. | `UrlPlayerEmulationTest.AFeatureGapFollowsTheDeclaredFeature` |
| `playback_rate_range` | `playbackRate` | By value | A playback rate outside the range the port declares. | `UrlPlayerEmulationTest.ARateGapFollowsTheDeclaredRange` |
| `unhonoured_setting` | `settings` | By value | A setting that steers Umbra's own pipeline and is explicitly set. It is reported at the next load, and at once when a setting that applies live is set during a session. | `UrlPlayerEmulationTest.UnhonouredSettingsAreGapsByPrefix` |
| `key_status_change` | `keystatuschange` | Always | DRM key status events. The platform player runs its own DRM sessions and reports none of them. The warning follows a load that is configured for ClearKey licence sessions. | `UrlPlayerEmulationTest.AnUnconditionalGapIsAGapOnEveryPort`<br>`PlayerUrlTest.ConfiguredClearKeyLicenceSessionsReportTheDrmEventGaps` |
| `drm_session_update` | `drmsessionupdate` | Always | DRM session update events. The platform player runs its own DRM sessions and reports none of them. The warning follows a load that is configured for ClearKey licence sessions. | `UrlPlayerEmulationTest.AnUnconditionalGapIsAGapOnEveryPort`<br>`PlayerUrlTest.ConfiguredClearKeyLicenceSessionsReportTheDrmEventGaps` |

## Settings that are not honoured

A key that equals a prefix below, or starts with a prefix that ends in a full stop, steers Umbra's own pipeline. On the URL-player path it has no effect, and setting it explicitly is the `unhonoured_setting` gap.

| Prefix | Reason |
|--------|--------|
| `abr.` | The platform player owns adaptation. |
| `buffer.` | The platform player owns its buffer. |
| `dash.` | The URL player plays HLS only. |
| `decode.` | The platform player owns decoding. |
| `demux.` | The platform player demultiplexes the media. |
| `drm.clearkey.keys` | The platform player cannot use Umbra's ClearKey CDM. |
| `drm.servers.org_w3_clearkey` | The platform player cannot use Umbra's ClearKey CDM. |
| `hls.` | The platform player is the HLS client. |
| `live.` | The platform player holds its own live latency. |
| `network.` | The platform fetches the media with its own network stack. |
| `playback.seek.fast_mode_snap` | The platform chooses the access point of a fast seek. |
| `playback.sync.` | The platform player synchronises audio and video. |
| `render.` | The platform player presents the video. |
| `streaming.` | The platform player handles failover and steering. |
