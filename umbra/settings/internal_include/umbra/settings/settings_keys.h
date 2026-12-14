#ifndef UMBRA_SETTINGS_SETTINGS_KEYS_H_
#define UMBRA_SETTINGS_SETTINGS_KEYS_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "absl/time/time.h"
#include "umbra/settings/setting_types.h"

namespace umbra::settings {

enum class AdsMediaPreferredDelivery {
  kProgressive,
  kStreaming,
  kAny,
};

enum class AdsSeekPlaySkippedBreaks {
  kLast,
  kAll,
  kNone,
};

enum class AdsUiKeyboardShortcutsDuringAds {
  kNone,
  kMediaKeysOnly,
  kAll,
};

enum class AudioDownmixMode {
  kAuto,
  kStereo,
  kNone,
};

enum class AudioResamplerQuality {
  kLow,
  kMedium,
  kHigh,
};

enum class DecodePreferHardware {
  kAuto,
  kAlways,
  kNever,
};

enum class DemuxFfmpegMode {
  kFallback,
  kPrefer,
  kOff,
};

enum class DrmDistinctiveIdentifier {
  kOptional,
  kRequired,
  kNotAllowed,
};

enum class DrmHdcpMinimumVersion {
  kNone,
  kHdcp10,
  kHdcp11,
  kHdcp12,
  kHdcp13,
  kHdcp14,
  kHdcp20,
  kHdcp21,
  kHdcp22,
  kHdcp23,
};

enum class DrmPersistentState {
  kOptional,
  kRequired,
  kNotAllowed,
};

enum class EngineMseManagedMediaSource {
  kAuto,
  kAlways,
  kNever,
};

enum class EngineOutputPath {
  kAuto,
  kMse,
  kWebcodecs,
};

enum class EngineThreading {
  kAuto,
  kSingle,
  kThreaded,
};

enum class NetworkCmcdMode {
  kHeader,
  kQuery,
};

enum class NetworkHttpCredentials {
  kOmit,
  kSameOrigin,
  kInclude,
};

enum class NetworkProtocolClockRecovery {
  kAuto,
  kPcr,
  kRtcp,
  kNone,
};

enum class NetworkRtspTransport {
  kAuto,
  kUdp,
  kTcp,
};

enum class NetworkSrtMode {
  kCaller,
  kListener,
  kRendezvous,
};

enum class NetworkSrtPbkeylen {
  k0,
  k16,
  k24,
  k32,
};

enum class NetworkTlsPostQuantum {
  kPrefer,
  kOff,
  kRequire,
};

enum class ObservabilityLogLevel {
  kVerbose,
  kDebug,
  kInfo,
  kWarning,
  kError,
};

enum class PerfProfile {
  kAuto,
  kStandard,
  kLowMemory,
};

enum class PlaybackDisplayRateMatch {
  kOff,
  kSeamless,
  kAlways,
};

enum class PlaybackPath {
  kAuto,
  kPipeline,
  kAvplayer,
};

enum class PlaybackSeekDefaultMode {
  kAccurate,
  kFast,
};

enum class PlaybackSeekFastModeSnap {
  kPrevious,
  kNearest,
};

enum class PlaybackSyncMode {
  kAudio,
  kDisplayResample,
};

enum class PlaybackVideoSurfaceType {
  kSurfaceView,
  kTextureView,
};

enum class PlaybackVideoTunneling {
  kOff,
  kAuto,
  kOn,
};

enum class RenderVideoScalingFilter {
  kLinear,
  kNearest,
};

enum class TextAutoSelect {
  kNone,
  kForced,
  kPreferredLanguage,
};

enum class TextCea608DefaultChannel {
  kCc1,
  kCc2,
  kCc3,
  kCc4,
};

enum class TextEdge {
  kNone,
  kRaised,
  kDepressed,
  kUniform,
  kDropShadow,
};

enum class TextFontFamily {
  kDefault,
  kMonospaceSerif,
  kProportionalSerif,
  kMonospaceSans,
  kProportionalSans,
  kCasual,
  kCursive,
  kSmallCaps,
};

enum class TextStyleSource {
  kSettings,
  kPlatform,
};

enum class UiFullscreenLockOrientation {
  kNone,
  kLandscape,
};

enum class UiFullscreenMode {
  kAuto,
  kElement,
  kPseudo,
  kNativeVideo,
};

enum class UiSpatialNavigation {
  kAuto,
  kOn,
  kOff,
};

inline constexpr Key<std::uint64_t> kAbrBandwidthMinSampleBytes{0};
inline constexpr Key<bool> kAbrCapToViewport{1};
inline constexpr Key<std::int64_t> kAbrDefaultBandwidthBps{2};
inline constexpr Key<bool> kAbrEnabled{3};
inline constexpr Key<absl::Duration> kAbrEstimatorFastHalfLifeMs{4};
inline constexpr Key<absl::Duration> kAbrEstimatorSlowHalfLifeMs{5};
inline constexpr Key<std::int64_t> kAbrMaxBitrateBps{6};
inline constexpr Key<std::int64_t> kAbrMaxHeight{7};
inline constexpr Key<absl::Duration> kAbrRenditionExclusionMs{8};
inline constexpr Key<absl::Duration> kAbrSwitchBufferMs{9};
inline constexpr Key<std::int64_t> kAdsBeaconTimeoutMs{10};
inline constexpr Key<bool> kAdsClickThroughPauseOnClick{11};
inline constexpr Key<bool> kAdsConsentChildDirectedEnabled{12};
inline constexpr Key<std::string> kAdsConsentGppString{13};
inline constexpr Key<bool> kAdsConsentLimitedAdsEnabled{14};
inline constexpr Key<std::string> kAdsConsentTcfString{15};
inline constexpr Key<bool> kAdsEnabled{16};
inline constexpr Key<bool> kAdsImaDebugEnabled{17};
inline constexpr Key<std::string> kAdsImaLocale{18};
inline constexpr Key<std::string> kAdsImaPpid{19};
inline constexpr Key<std::int64_t> kAdsInterstitialsAssetListTimeoutMs{20};
inline constexpr Key<bool> kAdsInterstitialsEnabled{21};
inline constexpr Key<std::int64_t> kAdsInterstitialsLookaheadMs{22};
inline constexpr Key<std::int64_t> kAdsMediaMaxBitrateKbps{23};
inline constexpr Key<AdsMediaPreferredDelivery> kAdsMediaPreferredDelivery{24};
inline constexpr Key<absl::Duration> kAdsPrefetchLeadMs{25};
inline constexpr Key<bool> kAdsPreloadEnabled{26};
inline constexpr Key<std::int64_t> kAdsRequestTimeoutMs{27};
inline constexpr Key<AdsSeekPlaySkippedBreaks> kAdsSeekPlaySkippedBreaks{28};
inline constexpr Key<std::string> kAdsTrackingAppBundle{29};
inline constexpr Key<bool> kAdsTrackingLimitAdTracking{30};
inline constexpr Key<AdsUiKeyboardShortcutsDuringAds>
    kAdsUiKeyboardShortcutsDuringAds{31};
inline constexpr Key<bool> kAdsUiShowCountdown{32};
inline constexpr Key<bool> kAdsUiShowPodPosition{33};
inline constexpr Key<std::uint64_t> kAdsVastMaxResponseBytes{34};
inline constexpr Key<std::int64_t> kAdsVastMaxWrapperDepth{35};
inline constexpr Key<absl::Duration> kAdsVastRequestTimeoutMs{36};
inline constexpr Key<AudioDownmixMode> kAudioDownmixMode{37};
inline constexpr Key<std::int64_t> kAudioOutputChannels{38};
inline constexpr Key<std::string> kAudioOutputDevice{39};
inline constexpr Key<AudioResamplerQuality> kAudioResamplerQuality{40};
inline constexpr Key<std::uint64_t> kBufferAudioMaxBytes{41};
inline constexpr Key<absl::Duration> kBufferBackGoalMs{42};
inline constexpr Key<absl::Duration> kBufferForwardGoalMs{43};
inline constexpr Key<absl::Duration> kBufferRebufferThresholdMs{44};
inline constexpr Key<absl::Duration> kBufferStartThresholdMs{45};
inline constexpr Key<std::uint64_t> kBufferVideoMaxBytes{46};
inline constexpr Key<std::string> kDashLiveDefaultUtcTimingUrl{47};
inline constexpr Key<std::int64_t> kDashLiveStartDelayMs{48};
inline constexpr Key<std::uint64_t> kDashMpdMaxBytes{49};
inline constexpr Key<bool> kDecodeAddonEnabled{50};
inline constexpr Key<std::string> kDecodeAddonUrl{51};
inline constexpr Key<bool> kDecodeAv1ApplyFilmGrain{52};
inline constexpr Key<std::int64_t> kDecodeAv1MaxFrameDelay{53};
inline constexpr Key<std::vector<std::string>> kDecodeBlocklistExtraDecoders{
    54};
inline constexpr Key<std::vector<std::string>> kDecodeBlocklistIgnoredEntries{
    55};
inline constexpr Key<std::int64_t> kDecodeDroppedFramesMaxPercent{56};
inline constexpr Key<absl::Duration> kDecodeDroppedFramesWindowMs{57};
inline constexpr Key<std::vector<std::string>> kDecodeExcludedCodecs{58};
inline constexpr Key<bool> kDecodeFallbackEnabled{59};
inline constexpr Key<DecodePreferHardware> kDecodePreferHardware{60};
inline constexpr Key<std::int64_t> kDecodeSoftwareMaxHeight{61};
inline constexpr Key<std::int64_t> kDecodeVideoMaxHeight{62};
inline constexpr Key<std::vector<std::string>> kDecodeVideoPreferredDecoders{
    63};
inline constexpr Key<std::int64_t> kDecodeVideoThreads{64};
inline constexpr Key<DemuxFfmpegMode> kDemuxFfmpegMode{65};
inline constexpr Key<bool> kDemuxMp4EditListsEnabled{66};
inline constexpr Key<std::int64_t> kDemuxTsProgramNumber{67};
inline constexpr Key<DrmDistinctiveIdentifier> kDrmDistinctiveIdentifier{68};
inline constexpr Key<DrmHdcpMinimumVersion> kDrmHdcpMinimumVersion{69};
inline constexpr Key<std::string> kDrmLicenseBodyTemplate{70};
inline constexpr Key<std::vector<std::string>> kDrmLicenseHeaders{71};
inline constexpr Key<std::string> kDrmLicenseResponseJsonPath{72};
inline constexpr Key<absl::Duration> kDrmLicenseTimeoutMs{73};
inline constexpr Key<DrmPersistentState> kDrmPersistentState{74};
inline constexpr Key<std::string> kDrmRobustnessAudio{75};
inline constexpr Key<std::string> kDrmRobustnessVideo{76};
inline constexpr Key<std::string> kDrmServersComAppleFps{77};
inline constexpr Key<std::string> kDrmServersComMicrosoftPlayready{78};
inline constexpr Key<std::string> kDrmServersComWidevineAlpha{79};
inline constexpr Key<std::string> kDrmServersOrgW3Clearkey{80};
inline constexpr Key<bool> kEngineMseAirplayAlternateSourceEnabled{81};
inline constexpr Key<EngineMseManagedMediaSource> kEngineMseManagedMediaSource{
    82};
inline constexpr Key<EngineOutputPath> kEngineOutputPath{83};
inline constexpr Key<EngineThreading> kEngineThreading{84};
inline constexpr Key<std::int64_t> kEngineThreadsDecoderMax{85};
inline constexpr Key<std::int64_t> kEngineThreadsMaxWorkers{86};
inline constexpr Key<absl::Duration> kEngineThreadsYieldBudgetMs{87};
inline constexpr Key<bool> kEngineUseWorker{88};
inline constexpr Key<bool> kHlsKeysAllowInsecureKeyUri{89};
inline constexpr Key<bool> kHlsLiveStalePlaylistFailover{90};
inline constexpr Key<std::int64_t> kHlsLiveStartOffsetMs{91};
inline constexpr Key<bool> kHlsParserStrict{92};
inline constexpr Key<std::int64_t> kLiveCatchupMaxRatePercent{93};
inline constexpr Key<std::int64_t> kLiveCatchupMinRatePercent{94};
inline constexpr Key<bool> kLiveLowLatencyEnabled{95};
inline constexpr Key<absl::Duration> kLiveMaxLatencyMs{96};
inline constexpr Key<absl::Duration> kLiveMinLatencyMs{97};
inline constexpr Key<absl::Duration> kLiveTargetLatencyMs{98};
inline constexpr Key<std::string> kNetworkCmcdContentId{99};
inline constexpr Key<bool> kNetworkCmcdEnabled{100};
inline constexpr Key<NetworkCmcdMode> kNetworkCmcdMode{101};
inline constexpr Key<bool> kNetworkCmsdEnabled{102};
inline constexpr Key<bool> kNetworkHttpAllowHttpsToHttpRedirect{103};
inline constexpr Key<bool> kNetworkHttpAllowsConstrainedNetworkAccess{104};
inline constexpr Key<bool> kNetworkHttpAllowsExpensiveNetworkAccess{105};
inline constexpr Key<bool> kNetworkHttpAssumeHttp3Capable{106};
inline constexpr Key<absl::Duration> kNetworkHttpConnectTimeoutMs{107};
inline constexpr Key<NetworkHttpCredentials> kNetworkHttpCredentials{108};
inline constexpr Key<std::int64_t> kNetworkHttpMaxRedirects{109};
inline constexpr Key<absl::Duration> kNetworkHttpReadTimeoutMs{110};
inline constexpr Key<bool> kNetworkHttpUsePriorityHints{111};
inline constexpr Key<std::string> kNetworkHttpUserAgent{112};
inline constexpr Key<absl::Duration> kNetworkPathwayExclusionMs{113};
inline constexpr Key<NetworkProtocolClockRecovery>
    kNetworkProtocolClockRecovery{114};
inline constexpr Key<absl::Duration> kNetworkProtocolJitterBufferMs{115};
inline constexpr Key<absl::Duration> kNetworkProtocolReconnectBackoffMs{116};
inline constexpr Key<std::int64_t> kNetworkProtocolReconnectMaxAttempts{117};
inline constexpr Key<absl::Duration> kNetworkRetryInitialBackoffMs{118};
inline constexpr Key<std::int64_t> kNetworkRetryMaxAttempts{119};
inline constexpr Key<absl::Duration> kNetworkRetryMaxBackoffMs{120};
inline constexpr Key<absl::Duration> kNetworkRtmpConnectTimeoutMs{121};
inline constexpr Key<NetworkRtspTransport> kNetworkRtspTransport{122};
inline constexpr Key<absl::Duration> kNetworkRtspUdpFallbackTimeoutMs{123};
inline constexpr Key<absl::Duration> kNetworkSrtConnectTimeoutMs{124};
inline constexpr Key<absl::Duration> kNetworkSrtLatencyMs{125};
inline constexpr Key<NetworkSrtMode> kNetworkSrtMode{126};
inline constexpr Key<NetworkSrtPbkeylen> kNetworkSrtPbkeylen{127};
inline constexpr Key<std::string> kNetworkSrtStreamid{128};
inline constexpr Key<NetworkTlsPostQuantum> kNetworkTlsPostQuantum{129};
inline constexpr Key<std::string> kNetworkUdpMulticastSourceFilter{130};
inline constexpr Key<std::string> kNetworkUdpMulticastInterface{131};
inline constexpr Key<std::uint64_t> kNetworkUdpReceiveBufferBytes{132};
inline constexpr Key<std::vector<std::string>> kObservabilityLogCategories{133};
inline constexpr Key<ObservabilityLogLevel> kObservabilityLogLevel{134};
inline constexpr Key<std::vector<std::string>> kObservabilityTraceCategories{
    135};
inline constexpr Key<std::int64_t> kPerfLowMemoryMaxVideoHeight{136};
inline constexpr Key<PerfProfile> kPerfProfile{137};
inline constexpr Key<bool> kPlaybackDisplayMatchDynamicRange{138};
inline constexpr Key<PlaybackDisplayRateMatch> kPlaybackDisplayRateMatch{139};
inline constexpr Key<PlaybackPath> kPlaybackPath{140};
inline constexpr Key<bool> kPlaybackPreservesPitch{141};
inline constexpr Key<double> kPlaybackRateMax{142};
inline constexpr Key<double> kPlaybackRateMin{143};
inline constexpr Key<PlaybackSeekDefaultMode> kPlaybackSeekDefaultMode{144};
inline constexpr Key<PlaybackSeekFastModeSnap> kPlaybackSeekFastModeSnap{145};
inline constexpr Key<std::int64_t> kPlaybackSyncAudioOffsetMs{146};
inline constexpr Key<std::int64_t> kPlaybackSyncFrameDropLatenessPercent{147};
inline constexpr Key<absl::Duration> kPlaybackSyncKeyframeSkipLagMs{148};
inline constexpr Key<PlaybackSyncMode> kPlaybackSyncMode{149};
inline constexpr Key<double> kPlaybackSyncResampleMaxChangePercent{150};
inline constexpr Key<PlaybackVideoSurfaceType> kPlaybackVideoSurfaceType{151};
inline constexpr Key<PlaybackVideoTunneling> kPlaybackVideoTunneling{152};
inline constexpr Key<absl::Duration> kPlayerEventsTimeupdateIntervalMs{153};
inline constexpr Key<bool> kQoeEnabled{154};
inline constexpr Key<std::int64_t> kQoeSnapshotIntervalMs{155};
inline constexpr Key<RenderVideoScalingFilter> kRenderVideoScalingFilter{156};
inline constexpr Key<std::uint64_t> kSourceProbeMaxBytes{157};
inline constexpr Key<std::uint64_t> kSourceReadAheadBytes{158};
inline constexpr Key<std::string> kSourceTypeHint{159};
inline constexpr Key<bool> kStreamingContentSteeringEnabled{160};
inline constexpr Key<bool> kStreamingFailoverEnabled{161};
inline constexpr Key<bool> kTextAssEnabled{162};
inline constexpr Key<TextAutoSelect> kTextAutoSelect{163};
inline constexpr Key<std::string> kTextBackgroundColour{164};
inline constexpr Key<std::int64_t> kTextBackgroundOpacityPercent{165};
inline constexpr Key<TextCea608DefaultChannel> kTextCea608DefaultChannel{166};
inline constexpr Key<bool> kTextCea708PreferOver608{167};
inline constexpr Key<bool> kTextCharsetAutoDetect{168};
inline constexpr Key<std::int64_t> kTextCueMemoryBudgetKb{169};
inline constexpr Key<TextEdge> kTextEdge{170};
inline constexpr Key<bool> kTextEnabled{171};
inline constexpr Key<TextFontFamily> kTextFontFamily{172};
inline constexpr Key<std::int64_t> kTextFontSizePercent{173};
inline constexpr Key<bool> kTextLayoutAvoidControls{174};
inline constexpr Key<std::int64_t> kTextLayoutSafeAreaPercent{175};
inline constexpr Key<std::int64_t> kTextPositionOffsetPercent{176};
inline constexpr Key<bool> kTextSideloadAutoDiscover{177};
inline constexpr Key<std::int64_t> kTextSideloadMaxBytes{178};
inline constexpr Key<std::string> kTextSrtFallbackEncoding{179};
inline constexpr Key<TextStyleSource> kTextStyleSource{180};
inline constexpr Key<std::string> kTextTextColour{181};
inline constexpr Key<std::int64_t> kTextTextOpacityPercent{182};
inline constexpr Key<std::int64_t> kTextTtmlMaxDocumentBytes{183};
inline constexpr Key<bool> kTextWebvttEnableStyleBlocks{184};
inline constexpr Key<std::int64_t> kTextWebvttMaxCueTextBytes{185};
inline constexpr Key<std::string> kTextWindowColour{186};
inline constexpr Key<std::int64_t> kTextWindowOpacityPercent{187};
inline constexpr Key<bool> kTracksAudioPreferDescriptions{188};
inline constexpr Key<std::vector<std::string>> kTracksAudioPreferredLanguages{
    189};
inline constexpr Key<absl::Duration> kUiControlsAutoHideMs{190};
inline constexpr Key<std::vector<std::string>> kUiControlsHidden{191};
inline constexpr Key<std::vector<std::string>> kUiControlsOrder{192};
inline constexpr Key<absl::Duration> kUiControlsSeekStepMs{193};
inline constexpr Key<double> kUiControlsVolumeStep{194};
inline constexpr Key<bool> kUiDoubleTapSeekEnabled{195};
inline constexpr Key<UiFullscreenLockOrientation> kUiFullscreenLockOrientation{
    196};
inline constexpr Key<UiFullscreenMode> kUiFullscreenMode{197};
inline constexpr Key<bool> kUiKeyboardShortcutsEnabled{198};
inline constexpr Key<bool> kUiNowPlayingEnabled{199};
inline constexpr Key<bool> kUiPipAutoEnter{200};
inline constexpr Key<bool> kUiPipEnabled{201};
inline constexpr Key<bool> kUiPipMirrorCaptions{202};
inline constexpr Key<UiSpatialNavigation> kUiSpatialNavigation{203};
inline constexpr Key<absl::Duration> kUiSpinnerDelayMs{204};

[[nodiscard]] Registry GetRegistry();

}

namespace umbra::settings {

template <>
struct EnumNames<AdsMediaPreferredDelivery> {
  static constexpr std::string_view kNames =
      "progressive\n"
      "streaming\n"
      "any\n";
};

template <>
struct EnumNames<AdsSeekPlaySkippedBreaks> {
  static constexpr std::string_view kNames =
      "last\n"
      "all\n"
      "none\n";
};

template <>
struct EnumNames<AdsUiKeyboardShortcutsDuringAds> {
  static constexpr std::string_view kNames =
      "none\n"
      "media_keys_only\n"
      "all\n";
};

template <>
struct EnumNames<AudioDownmixMode> {
  static constexpr std::string_view kNames =
      "auto\n"
      "stereo\n"
      "none\n";
};

template <>
struct EnumNames<AudioResamplerQuality> {
  static constexpr std::string_view kNames =
      "low\n"
      "medium\n"
      "high\n";
};

template <>
struct EnumNames<DecodePreferHardware> {
  static constexpr std::string_view kNames =
      "auto\n"
      "always\n"
      "never\n";
};

template <>
struct EnumNames<DemuxFfmpegMode> {
  static constexpr std::string_view kNames =
      "fallback\n"
      "prefer\n"
      "off\n";
};

template <>
struct EnumNames<DrmDistinctiveIdentifier> {
  static constexpr std::string_view kNames =
      "optional\n"
      "required\n"
      "not_allowed\n";
};

template <>
struct EnumNames<DrmHdcpMinimumVersion> {
  static constexpr std::string_view kNames =
      "none\n"
      "hdcp_1_0\n"
      "hdcp_1_1\n"
      "hdcp_1_2\n"
      "hdcp_1_3\n"
      "hdcp_1_4\n"
      "hdcp_2_0\n"
      "hdcp_2_1\n"
      "hdcp_2_2\n"
      "hdcp_2_3\n";
};

template <>
struct EnumNames<DrmPersistentState> {
  static constexpr std::string_view kNames =
      "optional\n"
      "required\n"
      "not_allowed\n";
};

template <>
struct EnumNames<EngineMseManagedMediaSource> {
  static constexpr std::string_view kNames =
      "auto\n"
      "always\n"
      "never\n";
};

template <>
struct EnumNames<EngineOutputPath> {
  static constexpr std::string_view kNames =
      "auto\n"
      "mse\n"
      "webcodecs\n";
};

template <>
struct EnumNames<EngineThreading> {
  static constexpr std::string_view kNames =
      "auto\n"
      "single\n"
      "threaded\n";
};

template <>
struct EnumNames<NetworkCmcdMode> {
  static constexpr std::string_view kNames =
      "header\n"
      "query\n";
};

template <>
struct EnumNames<NetworkHttpCredentials> {
  static constexpr std::string_view kNames =
      "omit\n"
      "same-origin\n"
      "include\n";
};

template <>
struct EnumNames<NetworkProtocolClockRecovery> {
  static constexpr std::string_view kNames =
      "auto\n"
      "pcr\n"
      "rtcp\n"
      "none\n";
};

template <>
struct EnumNames<NetworkRtspTransport> {
  static constexpr std::string_view kNames =
      "auto\n"
      "udp\n"
      "tcp\n";
};

template <>
struct EnumNames<NetworkSrtMode> {
  static constexpr std::string_view kNames =
      "caller\n"
      "listener\n"
      "rendezvous\n";
};

template <>
struct EnumNames<NetworkSrtPbkeylen> {
  static constexpr std::string_view kNames =
      "0\n"
      "16\n"
      "24\n"
      "32\n";
};

template <>
struct EnumNames<NetworkTlsPostQuantum> {
  static constexpr std::string_view kNames =
      "prefer\n"
      "off\n"
      "require\n";
};

template <>
struct EnumNames<ObservabilityLogLevel> {
  static constexpr std::string_view kNames =
      "verbose\n"
      "debug\n"
      "info\n"
      "warning\n"
      "error\n";
};

template <>
struct EnumNames<PerfProfile> {
  static constexpr std::string_view kNames =
      "auto\n"
      "standard\n"
      "low_memory\n";
};

template <>
struct EnumNames<PlaybackDisplayRateMatch> {
  static constexpr std::string_view kNames =
      "off\n"
      "seamless\n"
      "always\n";
};

template <>
struct EnumNames<PlaybackPath> {
  static constexpr std::string_view kNames =
      "auto\n"
      "pipeline\n"
      "avplayer\n";
};

template <>
struct EnumNames<PlaybackSeekDefaultMode> {
  static constexpr std::string_view kNames =
      "accurate\n"
      "fast\n";
};

template <>
struct EnumNames<PlaybackSeekFastModeSnap> {
  static constexpr std::string_view kNames =
      "previous\n"
      "nearest\n";
};

template <>
struct EnumNames<PlaybackSyncMode> {
  static constexpr std::string_view kNames =
      "audio\n"
      "display_resample\n";
};

template <>
struct EnumNames<PlaybackVideoSurfaceType> {
  static constexpr std::string_view kNames =
      "surface_view\n"
      "texture_view\n";
};

template <>
struct EnumNames<PlaybackVideoTunneling> {
  static constexpr std::string_view kNames =
      "off\n"
      "auto\n"
      "on\n";
};

template <>
struct EnumNames<RenderVideoScalingFilter> {
  static constexpr std::string_view kNames =
      "linear\n"
      "nearest\n";
};

template <>
struct EnumNames<TextAutoSelect> {
  static constexpr std::string_view kNames =
      "none\n"
      "forced\n"
      "preferred_language\n";
};

template <>
struct EnumNames<TextCea608DefaultChannel> {
  static constexpr std::string_view kNames =
      "cc1\n"
      "cc2\n"
      "cc3\n"
      "cc4\n";
};

template <>
struct EnumNames<TextEdge> {
  static constexpr std::string_view kNames =
      "none\n"
      "raised\n"
      "depressed\n"
      "uniform\n"
      "drop_shadow\n";
};

template <>
struct EnumNames<TextFontFamily> {
  static constexpr std::string_view kNames =
      "default\n"
      "monospace_serif\n"
      "proportional_serif\n"
      "monospace_sans\n"
      "proportional_sans\n"
      "casual\n"
      "cursive\n"
      "small_caps\n";
};

template <>
struct EnumNames<TextStyleSource> {
  static constexpr std::string_view kNames =
      "settings\n"
      "platform\n";
};

template <>
struct EnumNames<UiFullscreenLockOrientation> {
  static constexpr std::string_view kNames =
      "none\n"
      "landscape\n";
};

template <>
struct EnumNames<UiFullscreenMode> {
  static constexpr std::string_view kNames =
      "auto\n"
      "element\n"
      "pseudo\n"
      "native_video\n";
};

template <>
struct EnumNames<UiSpatialNavigation> {
  static constexpr std::string_view kNames =
      "auto\n"
      "on\n"
      "off\n";
};

}

#endif
