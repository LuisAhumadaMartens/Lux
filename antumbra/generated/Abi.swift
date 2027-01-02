public enum LuxStatus: Int32 {
  case ok = 0
  case invalidArgument = 1
  case invalidHandle = 2
  case unsupported = 3
  case bufferTooSmall = 4
  case wrongThread = 5
}

public enum LuxEventType: UInt32 {
  case loadStart = 0
  case progress = 1
  case suspend = 2
  case abort = 3
  case error = 4
  case emptied = 5
  case stalled = 6
  case loadedMetadata = 7
  case loadedData = 8
  case canPlay = 9
  case canPlayThrough = 10
  case playing = 11
  case waiting = 12
  case seeking = 13
  case seeked = 14
  case ended = 15
  case durationChange = 16
  case timeUpdate = 17
  case play = 18
  case pause = 19
  case rateChange = 20
  case resize = 21
  case volumeChange = 22
  case warning = 23
  case liveEdgeChange = 24
  case audioTrackAdd = 25
  case audioTrackRemove = 26
  case audioTracksChange = 27
  case videoTrackAdd = 28
  case videoTrackRemove = 29
  case videoTracksChange = 30
  case textTrackAdd = 31
  case textTrackRemove = 32
  case textTracksChange = 33
  case keyStatusChange = 34
  case drmSessionUpdate = 35
}

public enum LuxTextTrackKind: UInt32 {
  case subtitles = 0
  case captions = 1
  case descriptions = 2
  case chapters = 3
  case metadata = 4
}

public enum LuxTextTrackMode: UInt32 {
  case disabled = 0
  case hidden = 1
  case showing = 2
}

public enum LuxAudioTrackKind: UInt32 {
  case main = 0
  case alternative = 1
  case descriptions = 2
  case commentary = 3
  case dub = 4
  case sign = 5
  case emergency = 6
  case captions = 7
  case subtitles = 8
  case metadata = 9
}

public enum LuxVideoTrackKind: UInt32 {
  case main = 0
  case alternative = 1
  case descriptions = 2
  case commentary = 3
  case emergency = 4
  case captions = 5
  case subtitles = 6
  case sign = 7
  case metadata = 8
}

public enum LuxVideoCodecFamily: UInt32 {
  case unknown = 0
  case h264 = 1
  case hevc = 2
  case av1 = 3
  case vp9 = 4
  case vp8 = 5
  case theora = 6
}

public enum LuxVideoDynamicRange: UInt32 {
  case sdr = 0
  case pq = 1
  case hlg = 2
  case dolbyVision = 3
}

public enum LuxStyledCueFlag: UInt32 {
  case snapToLines = 1
  case lineAuto = 2
  case vertical = 4
  case sizeIsRegionExtent = 8
  case rightToLeft = 16
  case constrainSizeToAnchor = 32
  case assignId = 64
  case verticalGrowingRight = 128
}

public enum LuxStyledRunFlag: UInt32 {
  case hasTimestamp = 1
  case bold = 2
  case italic = 4
  case underline = 8
  case hasForegroundColor = 16
  case hasBackgroundColor = 32
  case hasEmphasisColor = 64
}

public enum LuxBitmapCueFlag: UInt32 {
  case hasRegion = 1
  case assignId = 2
}

public enum LuxAssCuePlacement: UInt32 {
  case notAss = 0
  case aligned = 1
  case positioned = 2
}

public enum LuxTextEmphasisStyle: UInt32 {
  case none = 0
  case auto = 1
  case filled = 2
  case open = 3
}

public enum LuxTextEmphasisSymbol: UInt32 {
  case circle = 0
  case dot = 1
  case sesame = 2
}

public enum LuxTextEmphasisPosition: UInt32 {
  case outside = 0
  case before = 1
  case after = 2
}

public enum LuxPreload: UInt32 {
  case none = 0
  case metadata = 1
  case auto = 2
}

public enum LuxCanPlayType: UInt32 {
  case none = 0
  case maybe = 1
  case probably = 2
}

public enum LuxTimeRangeKind: UInt32 {
  case buffered = 0
  case seekable = 1
}

public enum LuxStatistic: UInt32 {
  case averageInitialStartupTime = 0
  case startupFailures = 1
  case playbackFailurePercentage = 2
  case averagePlaybackStalledCount = 3
  case averageStalledTimePercentage = 4
  case averagePlaybackBitrate = 5
  case averageSegmentBitrate = 6
  case renditionSwitchCount = 7
  case droppedFrames = 8
  case liveLatency = 9
  case displayWidth = 10
  case displayHeight = 11
  case overloadHeight = 12
  case renditionCapHeight = 13
  case renditionCapReason = 14
  case playbackPath = 15
  case playbackPathReason = 16
  case audioUnderruns = 17
}

public enum LuxRenditionCapReason: UInt32 {
  case display = 0
  case decode = 1
  case setting = 2
}

public enum LuxPlaybackPath: UInt32 {
  case pipeline = 0
  case urlPlayer = 1
}

public enum LuxPlaybackPathReason: UInt32 {
  case default = 0
  case requested = 1
  case externalPlayback = 2
  case interstitials = 3
  case noUrlPlayer = 4
  case unsupportedSource = 5
}

public enum LuxUiLayout: UInt32 {
  case desktop = 0
  case mobile = 1
  case tv = 2
}

public enum LuxUiSection: UInt32 {
  case controls = 0
  case menu = 1
  case seekBar = 2
  case focus = 3
  case announcements = 4
  case modes = 5
  case themePalette = 6
  case themeTokens = 7
  case themeIcons = 8
  case themeAnimations = 9
  case themeSurfaces = 10
  case layout = 11
  case progress = 12
  case size = 13
  case themeFonts = 14
  case animation = 15
}

public enum LuxUiGamut: UInt32 {
  case srgb = 0
  case displayP3 = 1
  case rec2020 = 2
}

public enum LuxUiScheme: UInt32 {
  case dark = 0
  case light = 1
}

public enum LuxUiContrast: UInt32 {
  case standard = 0
  case high = 1
}

public enum LuxUiDensity: UInt32 {
  case desktop = 0
  case phone = 1
  case tablet = 2
  case tv = 3
}

public enum LuxUiMotion: UInt32 {
  case full = 0
  case reduced = 1
}

public enum LuxUiDynamicRange: UInt32 {
  case sdr = 0
  case hdr = 1
}

public enum LuxUiPresentation: UInt32 {
  case inline = 0
  case fullscreen = 1
  case pictureInPicture = 2
}

public enum LuxUiDirection: UInt32 {
  case up = 0
  case down = 1
  case left = 2
  case right = 3
}

public enum LuxUiSlot: UInt32 {
  case progress = 0
  case leading = 1
  case trailing = 2
}

public enum LuxUiTriState: UInt32 {
  case off = 0
  case on = 1
  case unchanged = 2
}

public enum LuxUiAdEvent: UInt32 {
  case breakStart = 0
  case adStart = 1
  case progress = 2
  case skippableStateChange = 3
  case pause = 4
  case resume = 5
  case breakEnd = 6
}

public enum LuxUiAdFlag: UInt32 {
  case skippable = 1
  case providerRendersUi = 2
  case providerOwnsSkip = 4
  case clickThrough = 8
}

public enum LuxThemeRegistrationFlag: UInt32 {
  case allowDowngrade = 1
  case allowPublisherChange = 2
}

public enum LuxUiEffect: UInt32 {
  case requestPresentation = 0
  case backToApp = 1
  case customAction = 2
  case menuChoice = 3
  case skipAd = 4
  case setCaptionMirroring = 5
  case adClickThrough = 6
  case adPause = 7
  case adResume = 8
  case playNext = 9
  case pluginChoice = 10
}

public enum LuxUiIntent: UInt32 {
  case togglePlay = 0
  case play = 1
  case pause = 2
  case seekSteps = 3
  case seekToFraction = 4
  case scrubBegin = 5
  case scrubMove = 6
  case scrubEnd = 7
  case scrubCancel = 8
  case setVolume = 9
  case volumeSteps = 10
  case toggleMute = 11
  case toggleFullscreen = 12
  case showControls = 13
  case hideControls = 14
  case toggleControls = 15
  case pointerActivity = 16
  case pointerEntered = 17
  case pointerLeft = 18
  case navigate = 19
  case back = 20
  case activateFocused = 21
  case activate = 22
  case focusControl = 23
  case focusTraverse = 24
  case focusChrome = 25
  case moveFocus = 26
  case openMenu = 27
  case menuNavigate = 28
  case menuBack = 29
  case menuActivate = 30
  case menuPick = 31
  case skipAd = 32
  case activateCustom = 33
  case passBack = 34
  case enterPip = 35
  case exitPip = 36
  case togglePip = 37
  case cancelPip = 38
  case appBackgrounded = 39
  case appForegrounded = 40
  case toggleCaptions = 41
  case seekToLive = 42
  case adClickThrough = 43
  case pointerTrackDistance = 44
  case cycleTimeMode = 45
  case useInput = 46
  case dismissNotice = 47
  case playNext = 48
  case cancelUpNext = 49
  case reportUpNext = 50
  case statisticsHoldBegin = 51
  case statisticsHoldMove = 52
  case statisticsHoldEnd = 53
  case statisticsHoldCancel = 54
  case statisticsShowCode = 55
  case statisticsEnterCode = 56
  case statisticsClose = 57
  case reportAdVolume = 58
  case toggleErrorDetails = 59
  case pointerLeftPlayer = 60
  case pointerEnteredPlayer = 61
  case setPictureRange = 62
}

public enum LuxUiPictureRange: UInt32 {
  case auto = 0
  case hdr = 1
  case sdr = 2
}

public enum LuxEvent {
  case loadStart(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case progress(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case suspend(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case abort(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case error(
    sequence: UInt64,
    currentTime: Double,
    duration: Double,
    errorCode: UInt32
  )
  case emptied(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case stalled(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case loadedMetadata(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case loadedData(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case canPlay(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case canPlayThrough(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case playing(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case waiting(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case seeking(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case seeked(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case ended(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case durationChange(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case timeUpdate(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case play(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case pause(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case rateChange(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case resize(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case volumeChange(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case warning(
    sequence: UInt64,
    currentTime: Double,
    duration: Double,
    errorCode: UInt32
  )
  case liveEdgeChange(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case audioTrackAdd(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case audioTrackRemove(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case audioTracksChange(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case videoTrackAdd(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case videoTrackRemove(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case videoTracksChange(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case textTrackAdd(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case textTrackRemove(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case textTracksChange(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case keyStatusChange(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
  case drmSessionUpdate(
    sequence: UInt64,
    currentTime: Double,
    duration: Double
  )
}
