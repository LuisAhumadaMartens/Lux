\file penumbra/interface/url_player_types.h
Value types of the optional URL player: its capabilities, its configuration and its description of the media.

A URL player is given a stream URL and fetches, demultiplexes, adapts, decodes and presents the media itself, as a
platform player such as `AVPlayer` does. The abstract interfaces that exchange these values are internal and not
installed; the
[port contract](https://github.com/LuisAhumadaMartens/Lux/blob/main/docs/architecture/port-contract.md#url-player)
documents each call, its thread and its errors.

\struct penumbra::UrlPlayerProtocols
Set of streaming protocols a URL player plays.

\var bool penumbra::UrlPlayerProtocols::hls
Whether the URL player plays HTTP Live Streaming.

\fn constexpr bool penumbra::UrlPlayerProtocols::operator==(const UrlPlayerProtocols&, const UrlPlayerProtocols&)
Compares every protocol.

\struct penumbra::UrlPlayerFeatures
What a URL player can do beyond playing a URL.

Umbra reads these to choose a playback path and to decide which API members the path cannot honour. A cleared
feature means the matching call returns `kUnimplemented`.

\var bool penumbra::UrlPlayerFeatures::external_playback
Whether the player can hand video to an external receiver, such as AirPlay video.

\var bool penumbra::UrlPlayerFeatures::interstitials
Whether the player can present requested interstitials and report their schedule, active identifier and elapsed time.

\var bool penumbra::UrlPlayerFeatures::audio_selection
Whether an audio track of the description can be selected.

\var bool penumbra::UrlPlayerFeatures::text_selection
Whether a text track of the description can be selected and is then rendered by the platform.

\var bool penumbra::UrlPlayerFeatures::video_ceiling
Whether a VideoCeiling limits the renditions the platform adapts over.

\var bool penumbra::UrlPlayerFeatures::pitch_control
Whether pitch preservation can be turned off. Without it the pitch is always preserved.

\var bool penumbra::UrlPlayerFeatures::fast_seek
Whether a fast seek may land on a nearby access point. Without it a fast seek is an accurate seek.

\var bool penumbra::UrlPlayerFeatures::wall_clock
Whether the media description carries a wall-clock anchor.

\fn constexpr bool penumbra::UrlPlayerFeatures::operator==(const UrlPlayerFeatures&, const UrlPlayerFeatures&)
Compares every feature.

\struct penumbra::UrlPlayerCapabilities
Declaration of a port's URL player in its capability set.

A port without a URL player returns the default value.

\var bool penumbra::UrlPlayerCapabilities::supported
Whether the port has a URL player. When unset, every other member holds its default.

\var UrlPlayerProtocols penumbra::UrlPlayerCapabilities::protocols
Protocols the URL player plays. A supported answer names at least one.

\var UrlPlayerFeatures penumbra::UrlPlayerCapabilities::features
Features the URL player declares.

\var double penumbra::UrlPlayerCapabilities::minimum_rate
Lowest positive playback rate, greater than zero and at most 1. A rate of zero always pauses.

\var double penumbra::UrlPlayerCapabilities::maximum_rate
Highest playback rate, finite and at least 1.

\var size_t penumbra::UrlPlayerCapabilities::max_players
Number of URL players that can exist at once, at least one when supported. It is separate from
PortLimits::max_players.

\fn constexpr bool penumbra::UrlPlayerCapabilities::operator==(const UrlPlayerCapabilities&, const UrlPlayerCapabilities&)
Compares every member.

\struct penumbra::UrlPlayerConfig
Configuration of one URL player, consumed at creation.

\var int penumbra::UrlPlayerConfig::api_version
Contract version of the caller, which must equal kApiVersion.

\var SeekTicket penumbra::UrlPlayerConfig::initial_ticket
First ticket of the player, which must not be zero.

\var std::string penumbra::UrlPlayerConfig::url
URL of the stream, which must not be empty. The platform fetches it after creation.

\var MediaTime penumbra::UrlPlayerConfig::start_position
Where the media clock starts. Unknown lets the platform choose, which is the live edge of a live stream.

\var std::optional<VideoCeiling> penumbra::UrlPlayerConfig::video_ceiling
Limit on the renditions the platform adapts over. Setting it needs UrlPlayerFeatures::video_ceiling.

\var DisplaySettings penumbra::UrlPlayerConfig::display
Display policy, with the meaning it has in PlayerConfig.

\var bool penumbra::UrlPlayerConfig::allow_external_playback
Whether the player may hand video to an external receiver. Setting it needs UrlPlayerFeatures::external_playback.

\var bool penumbra::UrlPlayerConfig::preserves_pitch
Whether the pitch is preserved at rates other than 1. Clearing it needs UrlPlayerFeatures::pitch_control.

\var double penumbra::UrlPlayerConfig::playback_rate
Initial playback rate, zero or within the declared range. A positive rate takes effect when the player is ready.

\var bool penumbra::UrlPlayerConfig::present_interstitials
Request native presentation and reporting for this load. The default withholds both. Requires
UrlPlayerFeatures::interstitials.

\struct penumbra::UrlTrack
One audio or text track that the platform offers for a stream.

\var std::string penumbra::UrlTrack::id
Identifier, unique within its list and stable while the player lives.

\var std::string penumbra::UrlTrack::label
Human-readable name, which may be empty.

\var std::string penumbra::UrlTrack::language
BCP 47 language tag, which may be empty.

\var bool penumbra::UrlTrack::descriptive
Whether the track describes the programme for accessibility: audio description for an audio track, or captions for
the deaf and hard of hearing for a text track.

\var bool penumbra::UrlTrack::selected
Whether the platform presents the track. At most one track of a list is selected.

\fn bool penumbra::UrlTrack::operator==(const UrlTrack&, const UrlTrack&)
Compares every member.

\struct penumbra::UrlInterstitial
One break in the primary item's content timeline.

\var std::string penumbra::UrlInterstitial::id
Stable identifier of the break, unique within the load.

\var MediaTime penumbra::UrlInterstitial::start
Position on the primary content clock where the break starts.

\var TimeDelta penumbra::UrlInterstitial::duration
Length of the break when known, otherwise unknown.

\var TimeDelta penumbra::UrlInterstitial::resume_offset
Offset from start to the primary content's resumption point. Zero resumes at the insertion point.
Unknown means the port cannot yet identify the resumption point.

\var bool penumbra::UrlInterstitial::restrict_skip
Whether the stream restricts skipping out of the playing break.

\var bool penumbra::UrlInterstitial::restrict_jump
Whether the stream restricts seeking forwards across this break.

\fn bool penumbra::UrlInterstitial::operator==(const UrlInterstitial&, const UrlInterstitial&)
Compares every member.

\struct penumbra::UrlMediaDescription
What the platform knows about the media of a URL player.

On the pipeline path Umbra derives all of this from its own demuxer. A URL player reports it instead, and signals
every change with a `MediaChanged` event.

\var Timeline penumbra::UrlMediaDescription::timeline
Duration and seekable range. The duration of a live stream is infinite.

\var bool penumbra::UrlMediaDescription::live
Whether the stream is live.

\var std::vector<TimeRange> penumbra::UrlMediaDescription::buffered
Ranges of media the platform has loaded, in ascending order and without overlap.

\var std::vector<UrlTrack> penumbra::UrlMediaDescription::audio_tracks
Audio tracks the platform offers.

\var std::vector<UrlTrack> penumbra::UrlMediaDescription::text_tracks
Text tracks the platform offers and renders itself.

\var int32_t penumbra::UrlMediaDescription::video_width
Width of the presented video in pixels, or zero when unknown or absent.

\var int32_t penumbra::UrlMediaDescription::video_height
Height of the presented video in pixels, or zero when unknown or absent.

\var std::optional<int64_t> penumbra::UrlMediaDescription::zero_date_unix_micros
Wall-clock time of media time zero, in microseconds since the Unix epoch. Unset when the stream carries no date or the
port lacks UrlPlayerFeatures::wall_clock.

\var bool penumbra::UrlMediaDescription::external_playback_active
Whether the video is currently presented by an external receiver.

\var std::vector<UrlInterstitial> penumbra::UrlMediaDescription::interstitials
Breaks known to this load, in presentation order. The port lists a break before starting it. Empty when presentation
was not requested.

\var std::optional<std::string> penumbra::UrlMediaDescription::active_interstitial_id
Identifier of the listed break now playing, or absent during primary content.

\var MediaTime penumbra::UrlMediaDescription::interstitial_time
Position since the start of the whole active break, across its assets. Unknown outside a break or when unavailable.

\fn bool penumbra::UrlMediaDescription::operator==(const UrlMediaDescription&, const UrlMediaDescription&)
Compares every member.
