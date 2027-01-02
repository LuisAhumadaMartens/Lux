export enum LuxStatus {
  Ok = 0,
  InvalidArgument = 1,
  InvalidHandle = 2,
  Unsupported = 3,
  BufferTooSmall = 4,
  WrongThread = 5,
}

export enum LuxEventType {
  LoadStart = 0,
  Progress = 1,
  Suspend = 2,
  Abort = 3,
  Error = 4,
  Emptied = 5,
  Stalled = 6,
  LoadedMetadata = 7,
  LoadedData = 8,
  CanPlay = 9,
  CanPlayThrough = 10,
  Playing = 11,
  Waiting = 12,
  Seeking = 13,
  Seeked = 14,
  Ended = 15,
  DurationChange = 16,
  TimeUpdate = 17,
  Play = 18,
  Pause = 19,
  RateChange = 20,
  Resize = 21,
  VolumeChange = 22,
  Warning = 23,
  LiveEdgeChange = 24,
  AudioTrackAdd = 25,
  AudioTrackRemove = 26,
  AudioTracksChange = 27,
  VideoTrackAdd = 28,
  VideoTrackRemove = 29,
  VideoTracksChange = 30,
  TextTrackAdd = 31,
  TextTrackRemove = 32,
  TextTracksChange = 33,
  KeyStatusChange = 34,
  DrmSessionUpdate = 35,
}

export enum LuxTextTrackKind {
  Subtitles = 0,
  Captions = 1,
  Descriptions = 2,
  Chapters = 3,
  Metadata = 4,
}

export enum LuxTextTrackMode {
  Disabled = 0,
  Hidden = 1,
  Showing = 2,
}

export enum LuxAudioTrackKind {
  Main = 0,
  Alternative = 1,
  Descriptions = 2,
  Commentary = 3,
  Dub = 4,
  Sign = 5,
  Emergency = 6,
  Captions = 7,
  Subtitles = 8,
  Metadata = 9,
}

export enum LuxVideoTrackKind {
  Main = 0,
  Alternative = 1,
  Descriptions = 2,
  Commentary = 3,
  Emergency = 4,
  Captions = 5,
  Subtitles = 6,
  Sign = 7,
  Metadata = 8,
}

export enum LuxVideoCodecFamily {
  Unknown = 0,
  H264 = 1,
  Hevc = 2,
  Av1 = 3,
  Vp9 = 4,
  Vp8 = 5,
  Theora = 6,
}

export enum LuxVideoDynamicRange {
  Sdr = 0,
  Pq = 1,
  Hlg = 2,
  DolbyVision = 3,
}

export enum LuxStyledCueFlag {
  SnapToLines = 1,
  LineAuto = 2,
  Vertical = 4,
  SizeIsRegionExtent = 8,
  RightToLeft = 16,
  ConstrainSizeToAnchor = 32,
  AssignId = 64,
  VerticalGrowingRight = 128,
}

export enum LuxStyledRunFlag {
  HasTimestamp = 1,
  Bold = 2,
  Italic = 4,
  Underline = 8,
  HasForegroundColor = 16,
  HasBackgroundColor = 32,
  HasEmphasisColor = 64,
}

export enum LuxBitmapCueFlag {
  HasRegion = 1,
  AssignId = 2,
}

export enum LuxAssCuePlacement {
  NotAss = 0,
  Aligned = 1,
  Positioned = 2,
}

export enum LuxTextEmphasisStyle {
  None = 0,
  Auto = 1,
  Filled = 2,
  Open = 3,
}

export enum LuxTextEmphasisSymbol {
  Circle = 0,
  Dot = 1,
  Sesame = 2,
}

export enum LuxTextEmphasisPosition {
  Outside = 0,
  Before = 1,
  After = 2,
}

export enum LuxPreload {
  None = 0,
  Metadata = 1,
  Auto = 2,
}

export enum LuxCanPlayType {
  None = 0,
  Maybe = 1,
  Probably = 2,
}

export enum LuxTimeRangeKind {
  Buffered = 0,
  Seekable = 1,
}

export enum LuxStatistic {
  AverageInitialStartupTime = 0,
  StartupFailures = 1,
  PlaybackFailurePercentage = 2,
  AveragePlaybackStalledCount = 3,
  AverageStalledTimePercentage = 4,
  AveragePlaybackBitrate = 5,
  AverageSegmentBitrate = 6,
  RenditionSwitchCount = 7,
  DroppedFrames = 8,
  LiveLatency = 9,
  DisplayWidth = 10,
  DisplayHeight = 11,
  OverloadHeight = 12,
  RenditionCapHeight = 13,
  RenditionCapReason = 14,
  PlaybackPath = 15,
  PlaybackPathReason = 16,
  AudioUnderruns = 17,
}

export enum LuxRenditionCapReason {
  Display = 0,
  Decode = 1,
  Setting = 2,
}

export enum LuxPlaybackPath {
  Pipeline = 0,
  UrlPlayer = 1,
}

export enum LuxPlaybackPathReason {
  Default = 0,
  Requested = 1,
  ExternalPlayback = 2,
  Interstitials = 3,
  NoUrlPlayer = 4,
  UnsupportedSource = 5,
}

export enum LuxUiLayout {
  Desktop = 0,
  Mobile = 1,
  Tv = 2,
}

export enum LuxUiSection {
  Controls = 0,
  Menu = 1,
  SeekBar = 2,
  Focus = 3,
  Announcements = 4,
  Modes = 5,
  ThemePalette = 6,
  ThemeTokens = 7,
  ThemeIcons = 8,
  ThemeAnimations = 9,
  ThemeSurfaces = 10,
  Layout = 11,
  Progress = 12,
  Size = 13,
  ThemeFonts = 14,
  Animation = 15,
}

export enum LuxUiGamut {
  Srgb = 0,
  DisplayP3 = 1,
  Rec2020 = 2,
}

export enum LuxUiScheme {
  Dark = 0,
  Light = 1,
}

export enum LuxUiContrast {
  Standard = 0,
  High = 1,
}

export enum LuxUiDensity {
  Desktop = 0,
  Phone = 1,
  Tablet = 2,
  Tv = 3,
}

export enum LuxUiMotion {
  Full = 0,
  Reduced = 1,
}

export enum LuxUiDynamicRange {
  Sdr = 0,
  Hdr = 1,
}

export enum LuxUiPresentation {
  Inline = 0,
  Fullscreen = 1,
  PictureInPicture = 2,
}

export enum LuxUiDirection {
  Up = 0,
  Down = 1,
  Left = 2,
  Right = 3,
}

export enum LuxUiSlot {
  Progress = 0,
  Leading = 1,
  Trailing = 2,
}

export enum LuxUiTriState {
  Off = 0,
  On = 1,
  Unchanged = 2,
}

export enum LuxUiAdEvent {
  BreakStart = 0,
  AdStart = 1,
  Progress = 2,
  SkippableStateChange = 3,
  Pause = 4,
  Resume = 5,
  BreakEnd = 6,
}

export enum LuxUiAdFlag {
  Skippable = 1,
  ProviderRendersUi = 2,
  ProviderOwnsSkip = 4,
  ClickThrough = 8,
}

export enum LuxThemeRegistrationFlag {
  AllowDowngrade = 1,
  AllowPublisherChange = 2,
}

export enum LuxUiEffect {
  RequestPresentation = 0,
  BackToApp = 1,
  CustomAction = 2,
  MenuChoice = 3,
  SkipAd = 4,
  SetCaptionMirroring = 5,
  AdClickThrough = 6,
  AdPause = 7,
  AdResume = 8,
  PlayNext = 9,
  PluginChoice = 10,
}

export enum LuxUiIntent {
  TogglePlay = 0,
  Play = 1,
  Pause = 2,
  SeekSteps = 3,
  SeekToFraction = 4,
  ScrubBegin = 5,
  ScrubMove = 6,
  ScrubEnd = 7,
  ScrubCancel = 8,
  SetVolume = 9,
  VolumeSteps = 10,
  ToggleMute = 11,
  ToggleFullscreen = 12,
  ShowControls = 13,
  HideControls = 14,
  ToggleControls = 15,
  PointerActivity = 16,
  PointerEntered = 17,
  PointerLeft = 18,
  Navigate = 19,
  Back = 20,
  ActivateFocused = 21,
  Activate = 22,
  FocusControl = 23,
  FocusTraverse = 24,
  FocusChrome = 25,
  MoveFocus = 26,
  OpenMenu = 27,
  MenuNavigate = 28,
  MenuBack = 29,
  MenuActivate = 30,
  MenuPick = 31,
  SkipAd = 32,
  ActivateCustom = 33,
  PassBack = 34,
  EnterPip = 35,
  ExitPip = 36,
  TogglePip = 37,
  CancelPip = 38,
  AppBackgrounded = 39,
  AppForegrounded = 40,
  ToggleCaptions = 41,
  SeekToLive = 42,
  AdClickThrough = 43,
  PointerTrackDistance = 44,
  CycleTimeMode = 45,
  UseInput = 46,
  DismissNotice = 47,
  PlayNext = 48,
  CancelUpNext = 49,
  ReportUpNext = 50,
  StatisticsHoldBegin = 51,
  StatisticsHoldMove = 52,
  StatisticsHoldEnd = 53,
  StatisticsHoldCancel = 54,
  StatisticsShowCode = 55,
  StatisticsEnterCode = 56,
  StatisticsClose = 57,
  ReportAdVolume = 58,
  ToggleErrorDetails = 59,
  PointerLeftPlayer = 60,
  PointerEnteredPlayer = 61,
  SetPictureRange = 62,
}

export enum LuxUiPictureRange {
  Auto = 0,
  Hdr = 1,
  Sdr = 2,
}

export interface LuxLoadStartEvent {
  readonly type: LuxEventType.LoadStart;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxProgressEvent {
  readonly type: LuxEventType.Progress;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxSuspendEvent {
  readonly type: LuxEventType.Suspend;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxAbortEvent {
  readonly type: LuxEventType.Abort;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxErrorEvent {
  readonly type: LuxEventType.Error;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
  readonly errorCode: number;
}

export interface LuxEmptiedEvent {
  readonly type: LuxEventType.Emptied;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxStalledEvent {
  readonly type: LuxEventType.Stalled;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxLoadedMetadataEvent {
  readonly type: LuxEventType.LoadedMetadata;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxLoadedDataEvent {
  readonly type: LuxEventType.LoadedData;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxCanPlayEvent {
  readonly type: LuxEventType.CanPlay;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxCanPlayThroughEvent {
  readonly type: LuxEventType.CanPlayThrough;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxPlayingEvent {
  readonly type: LuxEventType.Playing;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxWaitingEvent {
  readonly type: LuxEventType.Waiting;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxSeekingEvent {
  readonly type: LuxEventType.Seeking;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxSeekedEvent {
  readonly type: LuxEventType.Seeked;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxEndedEvent {
  readonly type: LuxEventType.Ended;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxDurationChangeEvent {
  readonly type: LuxEventType.DurationChange;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxTimeUpdateEvent {
  readonly type: LuxEventType.TimeUpdate;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxPlayEvent {
  readonly type: LuxEventType.Play;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxPauseEvent {
  readonly type: LuxEventType.Pause;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxRateChangeEvent {
  readonly type: LuxEventType.RateChange;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxResizeEvent {
  readonly type: LuxEventType.Resize;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxVolumeChangeEvent {
  readonly type: LuxEventType.VolumeChange;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxWarningEvent {
  readonly type: LuxEventType.Warning;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
  readonly errorCode: number;
}

export interface LuxLiveEdgeChangeEvent {
  readonly type: LuxEventType.LiveEdgeChange;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxAudioTrackAddEvent {
  readonly type: LuxEventType.AudioTrackAdd;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxAudioTrackRemoveEvent {
  readonly type: LuxEventType.AudioTrackRemove;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxAudioTracksChangeEvent {
  readonly type: LuxEventType.AudioTracksChange;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxVideoTrackAddEvent {
  readonly type: LuxEventType.VideoTrackAdd;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxVideoTrackRemoveEvent {
  readonly type: LuxEventType.VideoTrackRemove;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxVideoTracksChangeEvent {
  readonly type: LuxEventType.VideoTracksChange;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxTextTrackAddEvent {
  readonly type: LuxEventType.TextTrackAdd;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxTextTrackRemoveEvent {
  readonly type: LuxEventType.TextTrackRemove;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxTextTracksChangeEvent {
  readonly type: LuxEventType.TextTracksChange;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxKeyStatusChangeEvent {
  readonly type: LuxEventType.KeyStatusChange;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export interface LuxDrmSessionUpdateEvent {
  readonly type: LuxEventType.DrmSessionUpdate;
  readonly sequence: bigint;
  readonly currentTime: number;
  readonly duration: number;
}

export type LuxEvent =
  | LuxLoadStartEvent
  | LuxProgressEvent
  | LuxSuspendEvent
  | LuxAbortEvent
  | LuxErrorEvent
  | LuxEmptiedEvent
  | LuxStalledEvent
  | LuxLoadedMetadataEvent
  | LuxLoadedDataEvent
  | LuxCanPlayEvent
  | LuxCanPlayThroughEvent
  | LuxPlayingEvent
  | LuxWaitingEvent
  | LuxSeekingEvent
  | LuxSeekedEvent
  | LuxEndedEvent
  | LuxDurationChangeEvent
  | LuxTimeUpdateEvent
  | LuxPlayEvent
  | LuxPauseEvent
  | LuxRateChangeEvent
  | LuxResizeEvent
  | LuxVolumeChangeEvent
  | LuxWarningEvent
  | LuxLiveEdgeChangeEvent
  | LuxAudioTrackAddEvent
  | LuxAudioTrackRemoveEvent
  | LuxAudioTracksChangeEvent
  | LuxVideoTrackAddEvent
  | LuxVideoTrackRemoveEvent
  | LuxVideoTracksChangeEvent
  | LuxTextTrackAddEvent
  | LuxTextTrackRemoveEvent
  | LuxTextTracksChangeEvent
  | LuxKeyStatusChangeEvent
  | LuxDrmSessionUpdateEvent
;
