#ifndef UMBRA_UI_TYPES_H_
#define UMBRA_UI_TYPES_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "umbra/base/error_catalogue.h"
#include "umbra/theme/layout.h"

namespace umbra::ui {

using Micros = std::int64_t;

struct PlaybackWarned {
  base::ErrorCode code = base::ErrorCode::kPlayerInternal;
  base::ErrorSeverity severity = base::ErrorSeverity::kDegraded;
  bool retryable = false;
  std::uint64_t sequence = 0;
  friend bool operator==(const PlaybackWarned&,
                         const PlaybackWarned&) = default;
};

struct ConnectionLoss {
  int attempt = 0;
  int attempt_limit = 0;
  friend bool operator==(const ConnectionLoss&,
                         const ConnectionLoss&) = default;
};

enum class NoticeKind : std::uint8_t {
  kWarning,
  kConnectionLost,
  kConnectionRestored
};

struct Notice {
  NoticeKind kind = NoticeKind::kWarning;
  base::ErrorCode code = base::ErrorCode::kPlayerInternal;
  std::uint64_t sequence = 0;
  friend bool operator==(const Notice&, const Notice&) = default;
};

inline constexpr Micros kValueTextIntervalUs = 5'000'000;
inline constexpr Micros kPlayheadToleranceUs = 150'000;
inline constexpr Micros kPlayheadCatchUpLimitUs = 1'000'000;
inline constexpr Micros kPlayheadCatchUpSpanUs = 2'000'000;
inline constexpr Micros kLateFrameHoldUs = 2'000'000;
inline constexpr Micros kDragFrameHoldUs = 34'000;
inline constexpr Micros kNoticeHoldUs = 6'000'000;
inline constexpr int kLostAfterAttempts = 2;
inline constexpr std::int64_t kUpNextCountdownSeconds = 8;
inline constexpr Micros kUpNextStepUs = 1'000'000;
inline constexpr Micros kSkipFeedbackHoldUs = 720'000;
inline constexpr Micros kSkipSecondUs = 1'000'000;
inline constexpr Micros kSkipSmallestMoveUs = kSkipSecondUs / 2;
inline constexpr std::size_t kMaxCustomControls = 64;
inline constexpr std::size_t kMaxPendingAnimations = 32;

enum class ControlId : std::uint16_t {
  kPlayPause = 1,
  kSeekBar = 2,
  kMute = 3,
  kVolume = 4,
  kSettings = 5,
  kFullscreen = 6,
  kSkipAd = 7,
  kLive = 8,
  kAdLearnMore = 9,
  kPictureInPicture = 10,
  kReplayCentre = 11,
  kUpNextPlay = 12,
  kUpNextCancel = 13,
  kCaptions = 14,
  kHdr = 15,
  kFirstCustom = 64,
};

enum class Direction { kUp, kDown, kLeft, kRight };
enum class ControlKind {
  kButton,
  kToggleButton,
  kSlider,
  kMenuButton,
  kCustom
};
enum class Role {
  kButton,
  kSlider,
  kMenu,
  kMenuItem,
  kMenuItemRadio,
  kMenuItemCheckbox
};
enum class Slot { kProgress, kLeading, kTrailing };
enum class Layout { kDesktop, kMobile, kTv };
enum class VideoFit { kContain, kCover, kStretch };
enum class VideoFillMode { kSolid, kAmbient };
enum class Politeness { kPolite, kAssertive };
enum class AdInputOwner { kUi, kProvider };
enum class AdKeyboardShortcuts { kNone, kMediaKeysOnly, kAll };
enum class AdSkip { kNotSkippable, kWaiting, kAvailable };
enum class AdPhase { kLoading, kPlaying, kPaused, kBuffering };
enum class PresentationMode { kInline, kFullscreen, kPictureInPicture };
enum class DefaultSeekMode { kAccurate, kFast };

enum class DragSeekMode { kAccurate, kFast };
enum class ProgressRest { kHidden, kLine, kBuffered };
enum class ProgressWake { kAlways, kHover, kProximity };
enum class ProgressKnob { kAlways, kAwake, kNever };
enum class ProgressSegments { kNone, kChapters };
enum class AdMarks { kBlock, kDot };
enum class ProgressPreview { kNone, kTime, kThumbnail };
enum class TimeMode {
  kElapsedTotal,
  kElapsedRemaining,
  kSplitTotal,
  kSplitRemaining,
  kRemaining
};
enum class TimeSeparator { kSlash, kBar, kDot };
enum class ControlGlass { kFull, kInset, kAwake };
enum class CentrePlay { kNone, kBare, kDisc, kGlass };
enum class TouchPlayButton { kCentre, kBar, kBoth };

template <typename T>
constexpr std::array<T, 2> ActionPair(T main, T quiet, bool main_at_start) {
  return main_at_start ? std::array{main, quiet} : std::array{quiet, main};
}
enum class IdleMode { kHidden, kProgress };
enum class VolumeDirection { kSideways, kUpwards };
enum class SkipFeedback { kIcon, kNumber, kArrow };
enum class TimerKind {
  kAutoHide,
  kSpinner,
  kValueText,
  kLateFrame,
  kDragFrame,
  kNotice,
  kUpNext,
  kStatisticsReveal,
  kStatisticsHold,
  kStatisticsCode,
  kSkipFeedback
};
enum class MenuItemKind { kSubmenu, kChoice, kToggle };
enum class MenuAnswerState { kNone, kCorrect, kWrong };
enum class SizeMode { kFixed, kDynamic };

struct AspectRatio {
  std::int64_t width = 16;
  std::int64_t height = 9;
  friend bool operator==(const AspectRatio&, const AspectRatio&) = default;
};

struct SizingConfig {
  SizeMode mode = SizeMode::kFixed;
  AspectRatio aspect_ratio;
  std::optional<AspectRatio> min_aspect_ratio;
  std::optional<AspectRatio> max_aspect_ratio;
  bool follow_ads = false;
  friend bool operator==(const SizingConfig&, const SizingConfig&) = default;
};

struct PictureGeometry {
  std::int32_t display_width = 0;
  std::int32_t display_height = 0;
  std::int32_t sar_width = 1;
  std::int32_t sar_height = 1;
  std::int32_t rotation_degrees = 0;
  std::uint64_t period = 0;
  friend bool operator==(const PictureGeometry&,
                         const PictureGeometry&) = default;
};

enum class AnimationSlot : std::uint8_t {
  kControlsShow,
  kControlsHide,
  kLoading,
  kBuffering,
  kPlayPause,
  kVolume,
  kCaptionsToggle,
  kFullscreenToggle,
  kSeek,
  kScrub,
  kError
};
enum class AnimationDirection : std::uint8_t { kForwards, kBackwards };
enum class MotionPreference : std::uint8_t { kPlatform, kReduced, kFull };

inline constexpr std::size_t kAnimationSlotCount = 11;

[[nodiscard]] constexpr std::uint16_t AnimationSlotBit(AnimationSlot slot) {
  return static_cast<std::uint16_t>(1U << static_cast<unsigned>(slot));
}

inline constexpr std::uint16_t kAllAnimationSlots =
    static_cast<std::uint16_t>((1U << kAnimationSlotCount) - 1U);

struct TimeRange {
  Micros start_us = 0;
  Micros end_us = 0;
  friend bool operator==(const TimeRange&, const TimeRange&) = default;
};

struct Chapter {
  Micros start_us = 0;
  Micros end_us = 0;
  std::string title;
  friend bool operator==(const Chapter&, const Chapter&) = default;
};

enum class AdMarkerStyle : std::uint8_t { kHighlight, kPrimary };

struct AdTimelineMarker {
  Micros start_us = 0;
  Micros duration_us = 0;
  bool range = false;
  AdMarkerStyle style = AdMarkerStyle::kHighlight;
  bool played = false;
  friend bool operator==(const AdTimelineMarker&,
                         const AdTimelineMarker&) = default;
};

struct TextArg {
  std::string name;
  std::variant<std::int64_t, double, std::string> value;
  friend bool operator==(const TextArg&, const TextArg&) = default;
};

enum class QualityCodec : std::uint8_t {
  kUnknown,
  kH264,
  kHevc,
  kAv1,
  kVp9,
  kVp8,
  kTheora
};

enum class QualityRange : std::uint8_t { kSdr, kPq, kHlg, kDolbyVision };

enum class RangePreference : std::uint8_t { kAuto, kHdr, kSdr };

struct VideoChoice {
  RangePreference range = RangePreference::kAuto;
  QualityCodec codec = QualityCodec::kUnknown;
  friend bool operator==(const VideoChoice&, const VideoChoice&) = default;
};

struct MenuVideo {
  std::int32_t width = 0;
  std::int32_t height = 0;
  double frame_rate = 0;
  QualityCodec codec = QualityCodec::kUnknown;
  QualityRange range = QualityRange::kSdr;
  std::int64_t bitrate_bps = 0;
  friend bool operator==(const MenuVideo&, const MenuVideo&) = default;
};

struct MenuNode {
  std::string id;
  std::string label_key;
  MenuItemKind kind = MenuItemKind::kChoice;
  bool selected = false;
  std::vector<MenuNode> children;
  std::vector<TextArg> label_args;
  std::optional<MenuVideo> video = std::nullopt;
  std::string group{std::string_view{}};
  std::string body{std::string_view{}};
  std::optional<std::uint8_t> percentage = std::nullopt;
  MenuAnswerState answer = MenuAnswerState::kNone;
  bool action = false;
  bool disabled = false;
  friend bool operator==(const MenuNode&, const MenuNode&) = default;
};

struct ProgressStyle {
  std::int64_t rest_height_px = 0;
  std::int64_t awake_height_px = 0;
  double rest_opacity = 0;
  double near_opacity = 0.2;
  bool show_buffered = true;
  friend bool operator==(const ProgressStyle&, const ProgressStyle&) = default;
};

struct BottomShade {
  double height = 0;
  double rest_strength = 1;
  double near_strength = 1;
  double smallest_height = 0;
  friend bool operator==(const BottomShade&, const BottomShade&) = default;
};

enum class InputKind { kPointer, kTouch, kRemote };

struct HideDelays {
  std::int64_t pointer_ms = 0;
  std::int64_t touch_ms = 0;
  std::int64_t remote_ms = 0;
  friend bool operator==(const HideDelays&, const HideDelays&) = default;
};

struct ControlSpacing {
  std::int64_t gap_px = 0;
  std::int64_t button_gap_px = 0;
  std::int64_t row_gap_px = 0;
  std::int64_t side_px = 0;
  std::int64_t bottom_px = 0;
  std::int64_t captions_px = 0;
  friend bool operator==(const ControlSpacing&,
                         const ControlSpacing&) = default;
};

enum class ViewportControls {
  kWide,
  kCompact,
  kSmall,
  kNarrow,
  kUpright,
  kMinimal
};

[[nodiscard]] constexpr bool AllowsViewportControl(ViewportControls mode,
                                                   ControlId id) {
  if (mode == ViewportControls::kMinimal) {
    return id == ControlId::kPlayPause || id == ControlId::kFullscreen;
  }
  if ((mode == ViewportControls::kNarrow ||
       mode == ViewportControls::kUpright) &&
      (id == ControlId::kMute || id == ControlId::kVolume)) {
    return false;
  }
  if (mode != ViewportControls::kWide && mode != ViewportControls::kCompact &&
      id == ControlId::kCaptions) {
    return false;
  }
  if (id == ControlId::kHdr) {
    return mode == ViewportControls::kWide ||
           mode == ViewportControls::kUpright;
  }
  return mode == ViewportControls::kWide || id != ControlId::kPictureInPicture;
}

enum class FlatMenu : std::uint8_t { kNone, kSheet, kDrawer };

struct UiConfig {
  std::int64_t auto_hide_ms = 3000;
  std::optional<HideDelays> hide_delays = std::nullopt;
  std::int64_t seek_step_ms = 5000;
  DefaultSeekMode default_seek_mode = DefaultSeekMode::kAccurate;
  DragSeekMode drag_seek_mode = DragSeekMode::kAccurate;
  double volume_step = 0.05;
  std::int64_t spinner_delay_ms = 500;
  Layout layout = Layout::kDesktop;
  bool rtl = false;
  bool mirror_control_bar = true;
  VideoFit video_fit = VideoFit::kContain;
  VideoFillMode video_fill_mode = VideoFillMode::kSolid;
  std::string video_fill_color;
  std::vector<std::string> hidden_controls;
  ViewportControls viewport_controls = ViewportControls::kWide;
  std::vector<std::string> control_order;
  std::shared_ptr<const theme::ThemeLayout> theme_layout;
  ProgressRest progress_rest = ProgressRest::kBuffered;
  ProgressWake progress_wake = ProgressWake::kAlways;
  std::int64_t progress_proximity_px = 24;
  ProgressKnob progress_knob = ProgressKnob::kAlways;
  ProgressSegments progress_segments = ProgressSegments::kNone;
  ProgressPreview progress_preview = ProgressPreview::kTime;
  TimeMode time_mode = TimeMode::kElapsedTotal;
  TimeSeparator time_separator = TimeSeparator::kSlash;
  std::vector<TimeMode> time_toggle;
  std::uint64_t clock_theme_generation = 0;
  IdleMode controls_idle = IdleMode::kHidden;
  std::uint16_t animated_slots = 0;
  std::uint16_t reduced_animation_slots = 0;
  std::uint16_t tv_animation_slots = 0;
  bool themed_menu = false;
  bool captions_button = false;
  bool list_menu = false;
  bool panel_menu = false;
  bool detailed_menu = false;
  bool quality_bars = false;
  FlatMenu flat_menu = FlatMenu::kNone;
  bool statistics_in_menu = false;
  MotionPreference motion = MotionPreference::kPlatform;
  bool statistics = false;
  bool error_details = false;
  bool pip_enabled = true;
  bool pip_auto_enter = false;
  bool pip_mirror_captions = true;
  bool ads_show_countdown = true;
  bool ads_show_pod_position = true;
  AdKeyboardShortcuts ads_keyboard_shortcuts =
      AdKeyboardShortcuts::kMediaKeysOnly;
  SizingConfig size;
  std::optional<ProgressStyle> progress_style = std::nullopt;
  std::optional<BottomShade> bottom_shade = std::nullopt;
  std::optional<ControlSpacing> control_spacing = std::nullopt;
  bool control_shadows = false;
  ControlGlass control_glass = ControlGlass::kFull;
  CentrePlay centre_play = CentrePlay::kNone;
  TouchPlayButton touch_play_button = TouchPlayButton::kCentre;
  bool touch_picture_play_pause = false;
  bool main_action_at_start = false;
  bool focus_ring = false;
  std::int64_t touch_menu_cover_below_px = 800;
  std::int64_t touch_menu_inset_px = 10;
  bool compact_replay = false;
  bool compact_statistics = false;
  bool compact_settings_menu = false;
  bool compact_messages = false;
  bool compact_reconnect_in_bar = false;
  std::int64_t compact_reconnect_bar_bottom_px = 22;
  bool compact_ad_actions = false;
  bool compact_touch_seek_captions = false;
  VolumeDirection volume_direction = VolumeDirection::kSideways;
  bool volume_beside_play = false;
  SkipFeedback skip_feedback = SkipFeedback::kIcon;
  AdMarks ad_marks = AdMarks::kBlock;
  std::int64_t spinner_size_px = 0;
  [[nodiscard]] bool ControlBarRtl() const { return rtl && mirror_control_bar; }
  [[nodiscard]] std::int64_t HideDelayMs(std::optional<InputKind> input) const {
    if (!input.has_value() || !hide_delays.has_value()) {
      return auto_hide_ms;
    }
    switch (*input) {
      case InputKind::kPointer:
        return hide_delays->pointer_ms;
      case InputKind::kTouch:
        return hide_delays->touch_ms;
      case InputKind::kRemote:
        return hide_delays->remote_ms;
    }
    return auto_hide_ms;
  }
  friend bool operator==(const UiConfig&, const UiConfig&) = default;
};

}

#endif
