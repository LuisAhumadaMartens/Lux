#ifndef UMBRA_SETTINGS_SETTINGS_KEYS_H_
#define UMBRA_SETTINGS_SETTINGS_KEYS_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "absl/time/time.h"
#include "umbra/settings/setting_types.h"

namespace umbra::settings {

enum class AbrLlEstimator {
  kAuto,
  kChunkBurst,
  kRequest,
};

enum class AdsImaOmidAccessMode {
  kLimited,
  kCreative,
  kFull,
};

enum class AdsImaVpaidMode {
  kDisabled,
  kEnabled,
  kInsecure,
};

enum class AdsInterstitialsStrategy {
  kInPlace,
  kSecondPipeline,
};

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

enum class AdsUnsupportedModel {
  kPlayContent,
  kFail,
};

enum class AudioDownmixMode {
  kAuto,
  kStereo,
  kNone,
};

enum class AudioOutputLatencyHint {
  kInteractive,
  kBalanced,
  kPlayback,
};

enum class AudioResamplerQuality {
  kLow,
  kMedium,
  kHigh,
};

enum class AudioSessionCategory {
  kPlayback,
  kAmbient,
};

enum class AudioSessionMode {
  kMoviePlayback,
  kDefault,
  kSpokenAudio,
};

enum class AudioSessionRouteSharingPolicy {
  kDefault,
  kLongFormVideo,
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

enum class DrmEmeInitDataSource {
  kAuto,
  kManifest,
  kMediaElement,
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

enum class LiveBehindWindowRecovery {
  kSeekToWindowStart,
  kSeekToLive,
  kError,
};

enum class LiveClockSyncSource {
  kAuto,
  kManifest,
  kHttpDate,
  kDevice,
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

enum class PlaybackSeekDragMode {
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

enum class UiControlsIdle {
  kHidden,
  kProgress,
};

enum class UiControlsRtlLayout {
  kMirror,
  kMenusOnly,
};

enum class UiFullscreenLockOrientation {
  kNone,
  kLandscape,
  kContent,
};

enum class UiFullscreenMode {
  kAuto,
  kElement,
  kPseudo,
  kNativeVideo,
};

enum class UiMotionReduce {
  kPlatform,
  kAlways,
  kNever,
};

enum class UiProgressKnob {
  kAlways,
  kAwake,
  kNever,
};

enum class UiProgressPreview {
  kNone,
  kTime,
  kThumbnail,
};

enum class UiProgressRest {
  kHidden,
  kLine,
  kBuffered,
};

enum class UiProgressSegments {
  kNone,
  kChapters,
};

enum class UiProgressWake {
  kAlways,
  kHover,
  kProximity,
};

enum class UiSizeMode {
  kFixed,
  kDynamic,
};

enum class UiSpatialNavigation {
  kAuto,
  kOn,
  kOff,
};

enum class UiThemeSignature {
  kOptional,
  kRequired,
};

enum class UiTimeMode {
  kElapsedTotal,
  kElapsedRemaining,
  kSplitTotal,
  kSplitRemaining,
  kRemaining,
};

enum class UiVideoFillMode {
  kSolid,
  kAmbient,
};

enum class UiVideoFit {
  kContain,
  kCover,
  kStretch,
};

enum class VideoHdrMode {
  kAuto,
  kSdr,
};

enum class VideoToneMappingAlgorithm {
  kBt2390,
  kClip,
};

inline constexpr Key<std::uint64_t> kAbrBandwidthMinSampleBytes{0};
inline constexpr Key<bool> kAbrCapToViewport{1};
inline constexpr Key<std::int64_t> kAbrDefaultBandwidthBps{2};
inline constexpr Key<bool> kAbrEnabled{3};
inline constexpr Key<absl::Duration> kAbrEstimatorFastHalfLifeMs{4};
inline constexpr Key<absl::Duration> kAbrEstimatorSlowHalfLifeMs{5};
inline constexpr Key<absl::Duration> kAbrLlBurstGapMs{6};
inline constexpr Key<AbrLlEstimator> kAbrLlEstimator{7};
inline constexpr Key<std::uint64_t> kAbrLlMinBurstBytes{8};
inline constexpr Key<std::int64_t> kAbrMaxBitrateBps{9};
inline constexpr Key<std::int64_t> kAbrMaxHeight{10};
inline constexpr Key<absl::Duration> kAbrRenditionExclusionMs{11};
inline constexpr Key<absl::Duration> kAbrSwitchBufferMs{12};
inline constexpr Key<std::int64_t> kAdsBeaconTimeoutMs{13};
inline constexpr Key<bool> kAdsClickThroughPauseOnClick{14};
inline constexpr Key<bool> kAdsConsentChildDirectedEnabled{15};
inline constexpr Key<std::string> kAdsConsentGppString{16};
inline constexpr Key<bool> kAdsConsentLimitedAdsEnabled{17};
inline constexpr Key<std::string> kAdsConsentTcfString{18};
inline constexpr Key<bool> kAdsDashAlternativeMpdEnabled{19};
inline constexpr Key<bool> kAdsEnabled{20};
inline constexpr Key<bool> kAdsImaCustomPlaybackEnabled{21};
inline constexpr Key<bool> kAdsImaDebugEnabled{22};
inline constexpr Key<std::string> kAdsImaLocale{23};
inline constexpr Key<std::int64_t> kAdsImaMaxRedirects{24};
inline constexpr Key<AdsImaOmidAccessMode> kAdsImaOmidAccessMode{25};
inline constexpr Key<std::string> kAdsImaPpid{26};
inline constexpr Key<std::int64_t> kAdsImaSdkLoadTimeoutMs{27};
inline constexpr Key<AdsImaVpaidMode> kAdsImaVpaidMode{28};
inline constexpr Key<std::int64_t> kAdsInterstitialsAssetListTimeoutMs{29};
inline constexpr Key<bool> kAdsInterstitialsEnabled{30};
inline constexpr Key<std::int64_t> kAdsInterstitialsLookaheadMs{31};
inline constexpr Key<AdsInterstitialsStrategy> kAdsInterstitialsStrategy{32};
inline constexpr Key<std::int64_t> kAdsMediaMaxBitrateKbps{33};
inline constexpr Key<AdsMediaPreferredDelivery> kAdsMediaPreferredDelivery{34};
inline constexpr Key<absl::Duration> kAdsPrefetchLeadMs{35};
inline constexpr Key<bool> kAdsPreloadEnabled{36};
inline constexpr Key<std::int64_t> kAdsRequestTimeoutMs{37};
inline constexpr Key<AdsSeekPlaySkippedBreaks> kAdsSeekPlaySkippedBreaks{38};
inline constexpr Key<std::string> kAdsTrackingAppBundle{39};
inline constexpr Key<bool> kAdsTrackingLimitAdTracking{40};
inline constexpr Key<AdsUiKeyboardShortcutsDuringAds>
    kAdsUiKeyboardShortcutsDuringAds{41};
inline constexpr Key<bool> kAdsUiShowCountdown{42};
inline constexpr Key<bool> kAdsUiShowPodPosition{43};
inline constexpr Key<AdsUnsupportedModel> kAdsUnsupportedModel{44};
inline constexpr Key<std::uint64_t> kAdsVastMaxResponseBytes{45};
inline constexpr Key<std::int64_t> kAdsVastMaxWrapperDepth{46};
inline constexpr Key<absl::Duration> kAdsVastRequestTimeoutMs{47};
inline constexpr Key<AudioDownmixMode> kAudioDownmixMode{48};
inline constexpr Key<bool> kAudioFocusEnabled{49};
inline constexpr Key<std::int64_t> kAudioOutputChannels{50};
inline constexpr Key<std::string> kAudioOutputDevice{51};
inline constexpr Key<AudioOutputLatencyHint> kAudioOutputLatencyHint{52};
inline constexpr Key<std::int64_t> kAudioOutputQueueMs{53};
inline constexpr Key<bool> kAudioPauseOnRouteLoss{54};
inline constexpr Key<AudioResamplerQuality> kAudioResamplerQuality{55};
inline constexpr Key<bool> kAudioResumeAfterInterruption{56};
inline constexpr Key<AudioSessionCategory> kAudioSessionCategory{57};
inline constexpr Key<bool> kAudioSessionManage{58};
inline constexpr Key<AudioSessionMode> kAudioSessionMode{59};
inline constexpr Key<AudioSessionRouteSharingPolicy>
    kAudioSessionRouteSharingPolicy{60};
inline constexpr Key<std::uint64_t> kBufferAudioMaxBytes{61};
inline constexpr Key<absl::Duration> kBufferBackGoalMs{62};
inline constexpr Key<absl::Duration> kBufferForwardGoalMs{63};
inline constexpr Key<absl::Duration> kBufferRebufferThresholdMs{64};
inline constexpr Key<absl::Duration> kBufferStartThresholdMs{65};
inline constexpr Key<std::uint64_t> kBufferVideoMaxBytes{66};
inline constexpr Key<std::string> kDashLiveDefaultUtcTimingUrl{67};
inline constexpr Key<std::int64_t> kDashLiveStartDelayMs{68};
inline constexpr Key<bool> kDashLlChunkedAppend{69};
inline constexpr Key<bool> kDashLlEnabled{70};
inline constexpr Key<bool> kDashLlResyncEnabled{71};
inline constexpr Key<bool> kDashLlUseServiceDescription{72};
inline constexpr Key<std::uint64_t> kDashMpdMaxBytes{73};
inline constexpr Key<bool> kDecodeAddonEnabled{74};
inline constexpr Key<std::string> kDecodeAddonUrl{75};
inline constexpr Key<bool> kDecodeAllowSoftwareDecoders{76};
inline constexpr Key<bool> kDecodeAv1ApplyFilmGrain{77};
inline constexpr Key<std::int64_t> kDecodeAv1MaxFrameDelay{78};
inline constexpr Key<std::vector<std::string>> kDecodeBlocklistExtraDecoders{
    79};
inline constexpr Key<std::vector<std::string>> kDecodeBlocklistIgnoredEntries{
    80};
inline constexpr Key<std::int64_t> kDecodeDroppedFramesMaxPercent{81};
inline constexpr Key<absl::Duration> kDecodeDroppedFramesWindowMs{82};
inline constexpr Key<std::vector<std::string>> kDecodeExcludedCodecs{83};
inline constexpr Key<bool> kDecodeFallbackEnabled{84};
inline constexpr Key<DecodePreferHardware> kDecodePreferHardware{85};
inline constexpr Key<std::int64_t> kDecodeSoftwareMaxHeight{86};
inline constexpr Key<std::int64_t> kDecodeVideoMaxHeight{87};
inline constexpr Key<std::vector<std::string>> kDecodeVideoPreferredDecoders{
    88};
inline constexpr Key<std::int64_t> kDecodeVideoThreads{89};
inline constexpr Key<DemuxFfmpegMode> kDemuxFfmpegMode{90};
inline constexpr Key<bool> kDemuxMp4EditListsEnabled{91};
inline constexpr Key<std::int64_t> kDemuxTsProgramNumber{92};
inline constexpr Key<std::vector<std::string>> kDrmClearkeyKeys{93};
inline constexpr Key<DrmDistinctiveIdentifier> kDrmDistinctiveIdentifier{94};
inline constexpr Key<DrmEmeInitDataSource> kDrmEmeInitDataSource{95};
inline constexpr Key<DrmHdcpMinimumVersion> kDrmHdcpMinimumVersion{96};
inline constexpr Key<std::vector<std::string>> kDrmKeySystemPreference{97};
inline constexpr Key<std::string> kDrmLicenseBodyTemplate{98};
inline constexpr Key<std::vector<std::string>> kDrmLicenseHeaders{99};
inline constexpr Key<std::string> kDrmLicenseResponseJsonPath{100};
inline constexpr Key<absl::Duration> kDrmLicenseTimeoutMs{101};
inline constexpr Key<DrmPersistentState> kDrmPersistentState{102};
inline constexpr Key<bool> kDrmRobustnessAllowLower{103};
inline constexpr Key<std::string> kDrmRobustnessAudio{104};
inline constexpr Key<std::string> kDrmRobustnessVideo{105};
inline constexpr Key<std::string> kDrmServersComAppleFps{106};
inline constexpr Key<std::string> kDrmServersComMicrosoftPlayready{107};
inline constexpr Key<std::string> kDrmServersComWidevineAlpha{108};
inline constexpr Key<std::string> kDrmServersOrgW3Clearkey{109};
inline constexpr Key<bool> kEngineMseAirplayAlternateSourceEnabled{110};
inline constexpr Key<EngineMseManagedMediaSource> kEngineMseManagedMediaSource{
    111};
inline constexpr Key<EngineOutputPath> kEngineOutputPath{112};
inline constexpr Key<EngineThreading> kEngineThreading{113};
inline constexpr Key<std::int64_t> kEngineThreadsDecoderMax{114};
inline constexpr Key<std::int64_t> kEngineThreadsMaxWorkers{115};
inline constexpr Key<absl::Duration> kEngineThreadsYieldBudgetMs{116};
inline constexpr Key<bool> kEngineUseWorker{117};
inline constexpr Key<bool> kHlsKeysAllowInsecureKeyUri{118};
inline constexpr Key<bool> kHlsLiveStalePlaylistFailover{119};
inline constexpr Key<std::int64_t> kHlsLiveStartOffsetMs{120};
inline constexpr Key<bool> kHlsLlBlockingReload{121};
inline constexpr Key<double> kHlsLlBlockingReloadTimeoutFactor{122};
inline constexpr Key<bool> kHlsLlDeltaUpdates{123};
inline constexpr Key<bool> kHlsLlEnabled{124};
inline constexpr Key<bool> kHlsLlPreloadHints{125};
inline constexpr Key<bool> kHlsLlUseRenditionReports{126};
inline constexpr Key<bool> kHlsParserStrict{127};
inline constexpr Key<LiveBehindWindowRecovery> kLiveBehindWindowRecovery{128};
inline constexpr Key<std::int64_t> kLiveCatchupMaxRatePercent{129};
inline constexpr Key<std::int64_t> kLiveCatchupMinRatePercent{130};
inline constexpr Key<LiveClockSyncSource> kLiveClockSyncSource{131};
inline constexpr Key<bool> kLiveDvrEnabled{132};
inline constexpr Key<bool> kLiveLowLatencyEnabled{133};
inline constexpr Key<absl::Duration> kLiveMaxLatencyMs{134};
inline constexpr Key<absl::Duration> kLiveMinLatencyMs{135};
inline constexpr Key<absl::Duration> kLiveSeekToLiveThresholdMs{136};
inline constexpr Key<absl::Duration> kLiveTargetLatencyMs{137};
inline constexpr Key<std::string> kNetworkCmcdContentId{138};
inline constexpr Key<bool> kNetworkCmcdEnabled{139};
inline constexpr Key<NetworkCmcdMode> kNetworkCmcdMode{140};
inline constexpr Key<bool> kNetworkCmsdEnabled{141};
inline constexpr Key<bool> kNetworkHttpAllowHttpsToHttpRedirect{142};
inline constexpr Key<bool> kNetworkHttpAllowsConstrainedNetworkAccess{143};
inline constexpr Key<bool> kNetworkHttpAllowsExpensiveNetworkAccess{144};
inline constexpr Key<bool> kNetworkHttpAssumeHttp3Capable{145};
inline constexpr Key<absl::Duration> kNetworkHttpConnectTimeoutMs{146};
inline constexpr Key<NetworkHttpCredentials> kNetworkHttpCredentials{147};
inline constexpr Key<std::int64_t> kNetworkHttpMaxRedirects{148};
inline constexpr Key<absl::Duration> kNetworkHttpReadTimeoutMs{149};
inline constexpr Key<bool> kNetworkHttpUsePriorityHints{150};
inline constexpr Key<std::string> kNetworkHttpUserAgent{151};
inline constexpr Key<absl::Duration> kNetworkPathwayExclusionMs{152};
inline constexpr Key<NetworkProtocolClockRecovery>
    kNetworkProtocolClockRecovery{153};
inline constexpr Key<absl::Duration> kNetworkProtocolJitterBufferMs{154};
inline constexpr Key<absl::Duration> kNetworkProtocolReconnectBackoffMs{155};
inline constexpr Key<std::int64_t> kNetworkProtocolReconnectMaxAttempts{156};
inline constexpr Key<absl::Duration> kNetworkRetryInitialBackoffMs{157};
inline constexpr Key<std::int64_t> kNetworkRetryMaxAttempts{158};
inline constexpr Key<absl::Duration> kNetworkRetryMaxBackoffMs{159};
inline constexpr Key<absl::Duration> kNetworkRtmpConnectTimeoutMs{160};
inline constexpr Key<NetworkRtspTransport> kNetworkRtspTransport{161};
inline constexpr Key<absl::Duration> kNetworkRtspUdpFallbackTimeoutMs{162};
inline constexpr Key<absl::Duration> kNetworkSrtConnectTimeoutMs{163};
inline constexpr Key<absl::Duration> kNetworkSrtLatencyMs{164};
inline constexpr Key<NetworkSrtMode> kNetworkSrtMode{165};
inline constexpr Key<NetworkSrtPbkeylen> kNetworkSrtPbkeylen{166};
inline constexpr Key<std::string> kNetworkSrtStreamid{167};
inline constexpr Key<NetworkTlsPostQuantum> kNetworkTlsPostQuantum{168};
inline constexpr Key<std::string> kNetworkUdpMulticastSourceFilter{169};
inline constexpr Key<std::string> kNetworkUdpMulticastInterface{170};
inline constexpr Key<std::uint64_t> kNetworkUdpReceiveBufferBytes{171};
inline constexpr Key<std::vector<std::string>> kObservabilityLogCategories{172};
inline constexpr Key<ObservabilityLogLevel> kObservabilityLogLevel{173};
inline constexpr Key<std::vector<std::string>> kObservabilityTraceCategories{
    174};
inline constexpr Key<std::int64_t> kPerfLowMemoryMaxVideoHeight{175};
inline constexpr Key<PerfProfile> kPerfProfile{176};
inline constexpr Key<bool> kPlaybackBackgroundEnabled{177};
inline constexpr Key<bool> kPlaybackDisplayMatchDynamicRange{178};
inline constexpr Key<PlaybackDisplayRateMatch> kPlaybackDisplayRateMatch{179};
inline constexpr Key<std::int64_t> kPlaybackEnqueueAheadMs{180};
inline constexpr Key<bool> kPlaybackLifecyclePauseOnStop{181};
inline constexpr Key<PlaybackPath> kPlaybackPath{182};
inline constexpr Key<bool> kPlaybackPreservesPitch{183};
inline constexpr Key<double> kPlaybackRateMax{184};
inline constexpr Key<double> kPlaybackRateMin{185};
inline constexpr Key<PlaybackSeekDefaultMode> kPlaybackSeekDefaultMode{186};
inline constexpr Key<PlaybackSeekDragMode> kPlaybackSeekDragMode{187};
inline constexpr Key<PlaybackSeekFastModeSnap> kPlaybackSeekFastModeSnap{188};
inline constexpr Key<std::int64_t> kPlaybackSyncAudioOffsetMs{189};
inline constexpr Key<std::int64_t> kPlaybackSyncFrameDropLatenessPercent{190};
inline constexpr Key<absl::Duration> kPlaybackSyncKeyframeSkipLagMs{191};
inline constexpr Key<PlaybackSyncMode> kPlaybackSyncMode{192};
inline constexpr Key<double> kPlaybackSyncResampleMaxChangePercent{193};
inline constexpr Key<PlaybackVideoSurfaceType> kPlaybackVideoSurfaceType{194};
inline constexpr Key<PlaybackVideoTunneling> kPlaybackVideoTunneling{195};
inline constexpr Key<absl::Duration> kPlayerEventsTimeupdateIntervalMs{196};
inline constexpr Key<bool> kQoeEnabled{197};
inline constexpr Key<std::int64_t> kQoeSnapshotIntervalMs{198};
inline constexpr Key<RenderVideoScalingFilter> kRenderVideoScalingFilter{199};
inline constexpr Key<std::uint64_t> kSourceProbeMaxBytes{200};
inline constexpr Key<std::uint64_t> kSourceReadAheadBytes{201};
inline constexpr Key<std::string> kSourceTypeHint{202};
inline constexpr Key<bool> kStreamingContentSteeringEnabled{203};
inline constexpr Key<bool> kStreamingFailoverEnabled{204};
inline constexpr Key<bool> kTextAssEnabled{205};
inline constexpr Key<TextAutoSelect> kTextAutoSelect{206};
inline constexpr Key<std::string> kTextBackgroundColour{207};
inline constexpr Key<std::int64_t> kTextBackgroundOpacityPercent{208};
inline constexpr Key<std::string> kTextCaptionStyleId{209};
inline constexpr Key<TextCea608DefaultChannel> kTextCea608DefaultChannel{210};
inline constexpr Key<bool> kTextCea708PreferOver608{211};
inline constexpr Key<bool> kTextCharsetAutoDetect{212};
inline constexpr Key<std::int64_t> kTextCueMemoryBudgetKb{213};
inline constexpr Key<TextEdge> kTextEdge{214};
inline constexpr Key<bool> kTextEnabled{215};
inline constexpr Key<bool> kTextFollowSystemPreference{216};
inline constexpr Key<TextFontFamily> kTextFontFamily{217};
inline constexpr Key<std::int64_t> kTextFontSizePercent{218};
inline constexpr Key<bool> kTextLayoutAvoidControls{219};
inline constexpr Key<std::int64_t> kTextLayoutSafeAreaPercent{220};
inline constexpr Key<std::int64_t> kTextPositionOffsetPercent{221};
inline constexpr Key<bool> kTextSideloadAutoDiscover{222};
inline constexpr Key<std::int64_t> kTextSideloadMaxBytes{223};
inline constexpr Key<std::string> kTextSrtFallbackEncoding{224};
inline constexpr Key<TextStyleSource> kTextStyleSource{225};
inline constexpr Key<std::string> kTextTextColour{226};
inline constexpr Key<std::int64_t> kTextTextOpacityPercent{227};
inline constexpr Key<std::int64_t> kTextTtmlMaxDocumentBytes{228};
inline constexpr Key<bool> kTextWebvttEnableStyleBlocks{229};
inline constexpr Key<std::int64_t> kTextWebvttMaxCueTextBytes{230};
inline constexpr Key<std::string> kTextWindowColour{231};
inline constexpr Key<std::int64_t> kTextWindowOpacityPercent{232};
inline constexpr Key<bool> kTracksAudioPreferDescriptions{233};
inline constexpr Key<std::vector<std::string>> kTracksAudioPreferredLanguages{
    234};
inline constexpr Key<absl::Duration> kUiControlsAutoHideMs{235};
inline constexpr Key<std::vector<std::string>> kUiControlsHidden{236};
inline constexpr Key<UiControlsIdle> kUiControlsIdle{237};
inline constexpr Key<std::vector<std::string>> kUiControlsOrder{238};
inline constexpr Key<UiControlsRtlLayout> kUiControlsRtlLayout{239};
inline constexpr Key<absl::Duration> kUiControlsSeekStepMs{240};
inline constexpr Key<double> kUiControlsVolumeStep{241};
inline constexpr Key<std::vector<std::string>> kUiDoubleTapSeekDevices{242};
inline constexpr Key<bool> kUiDoubleTapSeekEnabled{243};
inline constexpr Key<UiFullscreenLockOrientation> kUiFullscreenLockOrientation{
    244};
inline constexpr Key<UiFullscreenMode> kUiFullscreenMode{245};
inline constexpr Key<bool> kUiFullscreenSwipeGesture{246};
inline constexpr Key<bool> kUiKeyboardShortcutsEnabled{247};
inline constexpr Key<std::string> kUiLayoutDesktop{248};
inline constexpr Key<std::string> kUiLayoutMobile{249};
inline constexpr Key<std::string> kUiLayoutTv{250};
inline constexpr Key<UiMotionReduce> kUiMotionReduce{251};
inline constexpr Key<bool> kUiNowPlayingEnabled{252};
inline constexpr Key<bool> kUiPipAutoEnter{253};
inline constexpr Key<bool> kUiPipEnabled{254};
inline constexpr Key<bool> kUiPipMirrorCaptions{255};
inline constexpr Key<UiProgressKnob> kUiProgressKnob{256};
inline constexpr Key<UiProgressPreview> kUiProgressPreview{257};
inline constexpr Key<std::int64_t> kUiProgressProximityPx{258};
inline constexpr Key<UiProgressRest> kUiProgressRest{259};
inline constexpr Key<UiProgressSegments> kUiProgressSegments{260};
inline constexpr Key<UiProgressWake> kUiProgressWake{261};
inline constexpr Key<std::string> kUiSizeAspectRatio{262};
inline constexpr Key<bool> kUiSizeDynamicFollowAds{263};
inline constexpr Key<std::string> kUiSizeDynamicMaxAspectRatio{264};
inline constexpr Key<std::string> kUiSizeDynamicMinAspectRatio{265};
inline constexpr Key<UiSizeMode> kUiSizeMode{266};
inline constexpr Key<UiSpatialNavigation> kUiSpatialNavigation{267};
inline constexpr Key<absl::Duration> kUiSpinnerDelayMs{268};
inline constexpr Key<bool> kUiSurfaceGlassEnabled{269};
inline constexpr Key<std::string> kUiThemeId{270};
inline constexpr Key<std::vector<std::string>> kUiThemeOptions{271};
inline constexpr Key<std::vector<std::string>> kUiThemePublishers{272};
inline constexpr Key<UiThemeSignature> kUiThemeSignature{273};
inline constexpr Key<std::int64_t> kUiThemeTrustMaxAgeDays{274};
inline constexpr Key<std::string> kUiThemeTrustUpdateUrl{275};
inline constexpr Key<UiTimeMode> kUiTimeMode{276};
inline constexpr Key<std::vector<std::string>> kUiTimeToggle{277};
inline constexpr Key<absl::Duration> kUiTvSeekStepMs{278};
inline constexpr Key<std::string> kUiVideoFillColor{279};
inline constexpr Key<std::string> kUiVideoFillFilter{280};
inline constexpr Key<UiVideoFillMode> kUiVideoFillMode{281};
inline constexpr Key<UiVideoFit> kUiVideoFit{282};
inline constexpr Key<VideoHdrMode> kVideoHdrMode{283};
inline constexpr Key<VideoToneMappingAlgorithm> kVideoToneMappingAlgorithm{284};

[[nodiscard]] Registry GetRegistry();

}

namespace umbra::settings {

template <>
struct EnumNames<AbrLlEstimator> {
  static constexpr std::string_view kNames =
      "auto\n"
      "chunk_burst\n"
      "request\n";
};

template <>
struct EnumNames<AdsImaOmidAccessMode> {
  static constexpr std::string_view kNames =
      "limited\n"
      "creative\n"
      "full\n";
};

template <>
struct EnumNames<AdsImaVpaidMode> {
  static constexpr std::string_view kNames =
      "disabled\n"
      "enabled\n"
      "insecure\n";
};

template <>
struct EnumNames<AdsInterstitialsStrategy> {
  static constexpr std::string_view kNames =
      "in_place\n"
      "second_pipeline\n";
};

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
struct EnumNames<AdsUnsupportedModel> {
  static constexpr std::string_view kNames =
      "play_content\n"
      "fail\n";
};

template <>
struct EnumNames<AudioDownmixMode> {
  static constexpr std::string_view kNames =
      "auto\n"
      "stereo\n"
      "none\n";
};

template <>
struct EnumNames<AudioOutputLatencyHint> {
  static constexpr std::string_view kNames =
      "interactive\n"
      "balanced\n"
      "playback\n";
};

template <>
struct EnumNames<AudioResamplerQuality> {
  static constexpr std::string_view kNames =
      "low\n"
      "medium\n"
      "high\n";
};

template <>
struct EnumNames<AudioSessionCategory> {
  static constexpr std::string_view kNames =
      "playback\n"
      "ambient\n";
};

template <>
struct EnumNames<AudioSessionMode> {
  static constexpr std::string_view kNames =
      "movie_playback\n"
      "default\n"
      "spoken_audio\n";
};

template <>
struct EnumNames<AudioSessionRouteSharingPolicy> {
  static constexpr std::string_view kNames =
      "default\n"
      "long_form_video\n";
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
struct EnumNames<DrmEmeInitDataSource> {
  static constexpr std::string_view kNames =
      "auto\n"
      "manifest\n"
      "media_element\n";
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
struct EnumNames<LiveBehindWindowRecovery> {
  static constexpr std::string_view kNames =
      "seek_to_window_start\n"
      "seek_to_live\n"
      "error\n";
};

template <>
struct EnumNames<LiveClockSyncSource> {
  static constexpr std::string_view kNames =
      "auto\n"
      "manifest\n"
      "http_date\n"
      "device\n";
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
struct EnumNames<PlaybackSeekDragMode> {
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
struct EnumNames<UiControlsIdle> {
  static constexpr std::string_view kNames =
      "hidden\n"
      "progress\n";
};

template <>
struct EnumNames<UiControlsRtlLayout> {
  static constexpr std::string_view kNames =
      "mirror\n"
      "menus-only\n";
};

template <>
struct EnumNames<UiFullscreenLockOrientation> {
  static constexpr std::string_view kNames =
      "none\n"
      "landscape\n"
      "content\n";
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
struct EnumNames<UiMotionReduce> {
  static constexpr std::string_view kNames =
      "platform\n"
      "always\n"
      "never\n";
};

template <>
struct EnumNames<UiProgressKnob> {
  static constexpr std::string_view kNames =
      "always\n"
      "awake\n"
      "never\n";
};

template <>
struct EnumNames<UiProgressPreview> {
  static constexpr std::string_view kNames =
      "none\n"
      "time\n"
      "thumbnail\n";
};

template <>
struct EnumNames<UiProgressRest> {
  static constexpr std::string_view kNames =
      "hidden\n"
      "line\n"
      "buffered\n";
};

template <>
struct EnumNames<UiProgressSegments> {
  static constexpr std::string_view kNames =
      "none\n"
      "chapters\n";
};

template <>
struct EnumNames<UiProgressWake> {
  static constexpr std::string_view kNames =
      "always\n"
      "hover\n"
      "proximity\n";
};

template <>
struct EnumNames<UiSizeMode> {
  static constexpr std::string_view kNames =
      "fixed\n"
      "dynamic\n";
};

template <>
struct EnumNames<UiSpatialNavigation> {
  static constexpr std::string_view kNames =
      "auto\n"
      "on\n"
      "off\n";
};

template <>
struct EnumNames<UiThemeSignature> {
  static constexpr std::string_view kNames =
      "optional\n"
      "required\n";
};

template <>
struct EnumNames<UiTimeMode> {
  static constexpr std::string_view kNames =
      "elapsed_total\n"
      "elapsed_remaining\n"
      "split_total\n"
      "split_remaining\n"
      "remaining\n";
};

template <>
struct EnumNames<UiVideoFillMode> {
  static constexpr std::string_view kNames =
      "solid\n"
      "ambient\n";
};

template <>
struct EnumNames<UiVideoFit> {
  static constexpr std::string_view kNames =
      "contain\n"
      "cover\n"
      "stretch\n";
};

template <>
struct EnumNames<VideoHdrMode> {
  static constexpr std::string_view kNames =
      "auto\n"
      "sdr\n";
};

template <>
struct EnumNames<VideoToneMappingAlgorithm> {
  static constexpr std::string_view kNames =
      "bt2390\n"
      "clip\n";
};

}

#endif
