package cat.lux

public enum class LuxStatus(public val value: Int) {
  Ok(0),
  InvalidArgument(1),
  InvalidHandle(2),
  Unsupported(3),
  BufferTooSmall(4),
  WrongThread(5),
}

public enum class LuxEventType(public val value: UInt) {
  LoadStart(0u),
  Progress(1u),
  Suspend(2u),
  Abort(3u),
  Error(4u),
  Emptied(5u),
  Stalled(6u),
  LoadedMetadata(7u),
  LoadedData(8u),
  CanPlay(9u),
  CanPlayThrough(10u),
  Playing(11u),
  Waiting(12u),
  Seeking(13u),
  Seeked(14u),
  Ended(15u),
  DurationChange(16u),
  TimeUpdate(17u),
  Play(18u),
  Pause(19u),
  RateChange(20u),
  Resize(21u),
  VolumeChange(22u),
  Warning(23u),
  LiveEdgeChange(24u),
  AudioTrackAdd(25u),
  AudioTrackRemove(26u),
  AudioTracksChange(27u),
  VideoTrackAdd(28u),
  VideoTrackRemove(29u),
  VideoTracksChange(30u),
  TextTrackAdd(31u),
  TextTrackRemove(32u),
  TextTracksChange(33u),
  KeyStatusChange(34u),
  DrmSessionUpdate(35u),
}

public enum class LuxTextTrackKind(public val value: UInt) {
  Subtitles(0u),
  Captions(1u),
  Descriptions(2u),
  Chapters(3u),
  Metadata(4u),
}

public enum class LuxTextTrackMode(public val value: UInt) {
  Disabled(0u),
  Hidden(1u),
  Showing(2u),
}

public enum class LuxAudioTrackKind(public val value: UInt) {
  Main(0u),
  Alternative(1u),
  Descriptions(2u),
  Commentary(3u),
  Dub(4u),
  Sign(5u),
  Emergency(6u),
  Captions(7u),
  Subtitles(8u),
  Metadata(9u),
}

public enum class LuxVideoTrackKind(public val value: UInt) {
  Main(0u),
  Alternative(1u),
  Descriptions(2u),
  Commentary(3u),
  Emergency(4u),
  Captions(5u),
  Subtitles(6u),
  Sign(7u),
  Metadata(8u),
}

public enum class LuxVideoCodecFamily(public val value: UInt) {
  Unknown(0u),
  H264(1u),
  Hevc(2u),
  Av1(3u),
  Vp9(4u),
  Vp8(5u),
  Theora(6u),
}

public enum class LuxVideoDynamicRange(public val value: UInt) {
  Sdr(0u),
  Pq(1u),
  Hlg(2u),
  DolbyVision(3u),
}

public enum class LuxStyledCueFlag(public val value: UInt) {
  SnapToLines(1u),
  LineAuto(2u),
  Vertical(4u),
  SizeIsRegionExtent(8u),
  RightToLeft(16u),
  ConstrainSizeToAnchor(32u),
  AssignId(64u),
  VerticalGrowingRight(128u),
}

public enum class LuxStyledRunFlag(public val value: UInt) {
  HasTimestamp(1u),
  Bold(2u),
  Italic(4u),
  Underline(8u),
  HasForegroundColor(16u),
  HasBackgroundColor(32u),
  HasEmphasisColor(64u),
}

public enum class LuxBitmapCueFlag(public val value: UInt) {
  HasRegion(1u),
  AssignId(2u),
}

public enum class LuxAssCuePlacement(public val value: UInt) {
  NotAss(0u),
  Aligned(1u),
  Positioned(2u),
}

public enum class LuxTextEmphasisStyle(public val value: UInt) {
  None(0u),
  Auto(1u),
  Filled(2u),
  Open(3u),
}

public enum class LuxTextEmphasisSymbol(public val value: UInt) {
  Circle(0u),
  Dot(1u),
  Sesame(2u),
}

public enum class LuxTextEmphasisPosition(public val value: UInt) {
  Outside(0u),
  Before(1u),
  After(2u),
}

public enum class LuxPreload(public val value: UInt) {
  None(0u),
  Metadata(1u),
  Auto(2u),
}

public enum class LuxCanPlayType(public val value: UInt) {
  None(0u),
  Maybe(1u),
  Probably(2u),
}

public enum class LuxTimeRangeKind(public val value: UInt) {
  Buffered(0u),
  Seekable(1u),
}

public enum class LuxStatistic(public val value: UInt) {
  AverageInitialStartupTime(0u),
  StartupFailures(1u),
  PlaybackFailurePercentage(2u),
  AveragePlaybackStalledCount(3u),
  AverageStalledTimePercentage(4u),
  AveragePlaybackBitrate(5u),
  AverageSegmentBitrate(6u),
  RenditionSwitchCount(7u),
  DroppedFrames(8u),
  LiveLatency(9u),
  DisplayWidth(10u),
  DisplayHeight(11u),
  OverloadHeight(12u),
  RenditionCapHeight(13u),
  RenditionCapReason(14u),
  PlaybackPath(15u),
  PlaybackPathReason(16u),
  AudioUnderruns(17u),
}

public enum class LuxRenditionCapReason(public val value: UInt) {
  Display(0u),
  Decode(1u),
  Setting(2u),
}

public enum class LuxPlaybackPath(public val value: UInt) {
  Pipeline(0u),
  UrlPlayer(1u),
}

public enum class LuxPlaybackPathReason(public val value: UInt) {
  Default(0u),
  Requested(1u),
  ExternalPlayback(2u),
  Interstitials(3u),
  NoUrlPlayer(4u),
  UnsupportedSource(5u),
}

public enum class LuxUiLayout(public val value: UInt) {
  Desktop(0u),
  Mobile(1u),
  Tv(2u),
}

public enum class LuxUiSection(public val value: UInt) {
  Controls(0u),
  Menu(1u),
  SeekBar(2u),
  Focus(3u),
  Announcements(4u),
  Modes(5u),
  ThemePalette(6u),
  ThemeTokens(7u),
  ThemeIcons(8u),
  ThemeAnimations(9u),
  ThemeSurfaces(10u),
  Layout(11u),
  Progress(12u),
  Size(13u),
  ThemeFonts(14u),
  Animation(15u),
}

public enum class LuxUiGamut(public val value: UInt) {
  Srgb(0u),
  DisplayP3(1u),
  Rec2020(2u),
}

public enum class LuxUiScheme(public val value: UInt) {
  Dark(0u),
  Light(1u),
}

public enum class LuxUiContrast(public val value: UInt) {
  Standard(0u),
  High(1u),
}

public enum class LuxUiDensity(public val value: UInt) {
  Desktop(0u),
  Phone(1u),
  Tablet(2u),
  Tv(3u),
}

public enum class LuxUiMotion(public val value: UInt) {
  Full(0u),
  Reduced(1u),
}

public enum class LuxUiDynamicRange(public val value: UInt) {
  Sdr(0u),
  Hdr(1u),
}

public enum class LuxUiPresentation(public val value: UInt) {
  Inline(0u),
  Fullscreen(1u),
  PictureInPicture(2u),
}

public enum class LuxUiDirection(public val value: UInt) {
  Up(0u),
  Down(1u),
  Left(2u),
  Right(3u),
}

public enum class LuxUiSlot(public val value: UInt) {
  Progress(0u),
  Leading(1u),
  Trailing(2u),
}

public enum class LuxUiTriState(public val value: UInt) {
  Off(0u),
  On(1u),
  Unchanged(2u),
}

public enum class LuxUiAdEvent(public val value: UInt) {
  BreakStart(0u),
  AdStart(1u),
  Progress(2u),
  SkippableStateChange(3u),
  Pause(4u),
  Resume(5u),
  BreakEnd(6u),
}

public enum class LuxUiAdFlag(public val value: UInt) {
  Skippable(1u),
  ProviderRendersUi(2u),
  ProviderOwnsSkip(4u),
  ClickThrough(8u),
}

public enum class LuxThemeRegistrationFlag(public val value: UInt) {
  AllowDowngrade(1u),
  AllowPublisherChange(2u),
}

public enum class LuxUiEffect(public val value: UInt) {
  RequestPresentation(0u),
  BackToApp(1u),
  CustomAction(2u),
  MenuChoice(3u),
  SkipAd(4u),
  SetCaptionMirroring(5u),
  AdClickThrough(6u),
  AdPause(7u),
  AdResume(8u),
  PlayNext(9u),
  PluginChoice(10u),
}

public enum class LuxUiIntent(public val value: UInt) {
  TogglePlay(0u),
  Play(1u),
  Pause(2u),
  SeekSteps(3u),
  SeekToFraction(4u),
  ScrubBegin(5u),
  ScrubMove(6u),
  ScrubEnd(7u),
  ScrubCancel(8u),
  SetVolume(9u),
  VolumeSteps(10u),
  ToggleMute(11u),
  ToggleFullscreen(12u),
  ShowControls(13u),
  HideControls(14u),
  ToggleControls(15u),
  PointerActivity(16u),
  PointerEntered(17u),
  PointerLeft(18u),
  Navigate(19u),
  Back(20u),
  ActivateFocused(21u),
  Activate(22u),
  FocusControl(23u),
  FocusTraverse(24u),
  FocusChrome(25u),
  MoveFocus(26u),
  OpenMenu(27u),
  MenuNavigate(28u),
  MenuBack(29u),
  MenuActivate(30u),
  MenuPick(31u),
  SkipAd(32u),
  ActivateCustom(33u),
  PassBack(34u),
  EnterPip(35u),
  ExitPip(36u),
  TogglePip(37u),
  CancelPip(38u),
  AppBackgrounded(39u),
  AppForegrounded(40u),
  ToggleCaptions(41u),
  SeekToLive(42u),
  AdClickThrough(43u),
  PointerTrackDistance(44u),
  CycleTimeMode(45u),
  UseInput(46u),
  DismissNotice(47u),
  PlayNext(48u),
  CancelUpNext(49u),
  ReportUpNext(50u),
  StatisticsHoldBegin(51u),
  StatisticsHoldMove(52u),
  StatisticsHoldEnd(53u),
  StatisticsHoldCancel(54u),
  StatisticsShowCode(55u),
  StatisticsEnterCode(56u),
  StatisticsClose(57u),
  ReportAdVolume(58u),
  ToggleErrorDetails(59u),
  PointerLeftPlayer(60u),
  PointerEnteredPlayer(61u),
  SetPictureRange(62u),
}

public enum class LuxUiPictureRange(public val value: UInt) {
  Auto(0u),
  Hdr(1u),
  Sdr(2u),
}

public sealed interface LuxEvent {
  public val type: LuxEventType
  public val sequence: ULong
  public val currentTime: Double
  public val duration: Double
  public val errorCode: UInt?
    get() = null
}

public data class LuxLoadStartEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.LoadStart
}

public data class LuxProgressEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.Progress
}

public data class LuxSuspendEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.Suspend
}

public data class LuxAbortEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.Abort
}

public data class LuxErrorEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double,
  override val errorCode: UInt
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.Error
}

public data class LuxEmptiedEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.Emptied
}

public data class LuxStalledEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.Stalled
}

public data class LuxLoadedMetadataEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.LoadedMetadata
}

public data class LuxLoadedDataEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.LoadedData
}

public data class LuxCanPlayEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.CanPlay
}

public data class LuxCanPlayThroughEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.CanPlayThrough
}

public data class LuxPlayingEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.Playing
}

public data class LuxWaitingEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.Waiting
}

public data class LuxSeekingEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.Seeking
}

public data class LuxSeekedEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.Seeked
}

public data class LuxEndedEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.Ended
}

public data class LuxDurationChangeEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.DurationChange
}

public data class LuxTimeUpdateEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.TimeUpdate
}

public data class LuxPlayEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.Play
}

public data class LuxPauseEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.Pause
}

public data class LuxRateChangeEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.RateChange
}

public data class LuxResizeEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.Resize
}

public data class LuxVolumeChangeEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.VolumeChange
}

public data class LuxWarningEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double,
  override val errorCode: UInt
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.Warning
}

public data class LuxLiveEdgeChangeEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.LiveEdgeChange
}

public data class LuxAudioTrackAddEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.AudioTrackAdd
}

public data class LuxAudioTrackRemoveEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.AudioTrackRemove
}

public data class LuxAudioTracksChangeEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.AudioTracksChange
}

public data class LuxVideoTrackAddEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.VideoTrackAdd
}

public data class LuxVideoTrackRemoveEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.VideoTrackRemove
}

public data class LuxVideoTracksChangeEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.VideoTracksChange
}

public data class LuxTextTrackAddEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.TextTrackAdd
}

public data class LuxTextTrackRemoveEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.TextTrackRemove
}

public data class LuxTextTracksChangeEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.TextTracksChange
}

public data class LuxKeyStatusChangeEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.KeyStatusChange
}

public data class LuxDrmSessionUpdateEvent(
  override val sequence: ULong,
  override val currentTime: Double,
  override val duration: Double
) : LuxEvent {
  public override val type: LuxEventType = LuxEventType.DrmSessionUpdate
}
