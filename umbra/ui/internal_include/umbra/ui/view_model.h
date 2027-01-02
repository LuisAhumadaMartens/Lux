#ifndef UMBRA_UI_VIEW_MODEL_H_
#define UMBRA_UI_VIEW_MODEL_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "umbra/base/error_catalogue.h"
#include "umbra/theme/layout.h"
#include "umbra/ui/error_facts.h"
#include "umbra/ui/state.h"
#include "umbra/ui/types.h"

namespace umbra::ui {

struct ValueText {
  std::string key;
  std::vector<TextArg> args;
  friend bool operator==(const ValueText&, const ValueText&) = default;
};

struct ControlView {
  ControlId id = ControlId::kPlayPause;
  std::string name;
  ControlKind kind = ControlKind::kButton;
  Role role = Role::kButton;
  Slot slot = Slot::kLeading;
  bool visible = false;
  bool enabled = false;
  bool focusable = false;
  bool leads_ads = false;
  std::optional<bool> pressed;
  std::optional<bool> expanded;
  std::string label_key;
  std::string icon_token;
  std::optional<ValueText> value_text;
  double value_min = 0;
  double value_max = 0;
  double value_now = 0;
  friend bool operator==(const ControlView&, const ControlView&) = default;
};

struct FocusEdges {
  ControlId id = ControlId::kPlayPause;
  std::optional<ControlId> up;
  std::optional<ControlId> down;
  std::optional<ControlId> left;
  std::optional<ControlId> right;
  friend bool operator==(const FocusEdges&, const FocusEdges&) = default;
};

struct ControlsSection {
  std::uint64_t version = 0;
  std::vector<ControlView> controls;
  friend bool operator==(const ControlsSection&,
                         const ControlsSection&) = default;
};

struct MenuSection {
  std::uint64_t version = 0;
  bool open = false;
  bool plugin = false;
  std::vector<std::uint32_t> path;
  std::uint32_t highlighted = 0;
  std::uint32_t category = 0;
  std::shared_ptr<const MenuNode> root;
  friend bool operator==(const MenuSection&, const MenuSection&) = default;
};

struct ScrubPreview {
  double fraction = 0;
  Micros position_us = 0;
  friend bool operator==(const ScrubPreview&, const ScrubPreview&) = default;
};

struct AdPlayback {
  Playhead playhead;
  std::optional<Micros> duration_us;
  friend bool operator==(const AdPlayback&, const AdPlayback&) = default;
};

struct SeekBarSection {
  std::uint64_t version = 0;
  Playhead playhead;
  Micros duration_us = 0;
  bool duration_known = false;
  bool live = false;
  bool at_live_edge = false;
  Micros window_start_us = 0;
  Micros window_end_us = 0;
  std::vector<TimeRange> buffered;
  std::vector<AdTimelineMarker> ad_markers;
  std::optional<ScrubPreview> scrub;
  std::optional<Micros> live_offset_us = std::nullopt;
  std::vector<Chapter> chapters;
  std::optional<AdPlayback> ad = std::nullopt;
  friend bool operator==(const SeekBarSection&,
                         const SeekBarSection&) = default;
};

struct FocusSection {
  std::uint64_t version = 0;
  std::optional<ControlId> target;
  ControlId restore = ControlId::kPlayPause;
  std::vector<FocusEdges> edges;
  friend bool operator==(const FocusSection&, const FocusSection&) = default;
};

struct AnnouncementsSection {
  std::uint64_t version = 0;
  std::vector<Announcement> queue;
  friend bool operator==(const AnnouncementsSection&,
                         const AnnouncementsSection&) = default;
};

struct LayoutItemView {
  theme::LayoutItemKind kind = theme::LayoutItemKind::kSpacer;
  std::string slot;
  bool grow = false;
  std::vector<ControlId> controls;
  friend bool operator==(const LayoutItemView&,
                         const LayoutItemView&) = default;
};

struct LayoutRowView {
  std::vector<LayoutItemView> items;
  friend bool operator==(const LayoutRowView&, const LayoutRowView&) = default;
};

struct LayoutRegionView {
  std::string name;
  std::string surface;
  std::vector<LayoutRowView> rows;
  friend bool operator==(const LayoutRegionView&,
                         const LayoutRegionView&) = default;
};

struct LayoutSection {
  std::uint64_t version = 0;
  bool active = false;
  std::string name;
  std::vector<LayoutRegionView> regions;
  std::vector<ControlId> ad_band;
  std::optional<ControlSpacing> spacing = std::nullopt;
  bool shadows = false;
  ControlGlass glass = ControlGlass::kFull;
  CentrePlay centre_play = CentrePlay::kNone;
  VolumeDirection volume_direction = VolumeDirection::kSideways;
  SkipFeedback skip_feedback = SkipFeedback::kIcon;
  std::int64_t spinner_size_px = 0;
  friend bool operator==(const LayoutSection&, const LayoutSection&) = default;
};

struct ProgressSection {
  std::uint64_t version = 0;
  bool visible = false;
  bool awake = false;
  ProgressRest rest = ProgressRest::kBuffered;
  ProgressWake wake = ProgressWake::kAlways;
  std::int64_t proximity_px = 24;
  ProgressKnob knob = ProgressKnob::kAlways;
  ProgressSegments segments = ProgressSegments::kNone;
  AdMarks ad_marks = AdMarks::kBlock;
  ProgressPreview preview = ProgressPreview::kTime;
  IdleMode idle = IdleMode::kHidden;
  TimeMode time_mode = TimeMode::kElapsedTotal;
  bool time_toggle = false;
  TimeSeparator time_separator = TimeSeparator::kSlash;
  std::optional<ProgressStyle> style = std::nullopt;
  std::optional<BottomShade> bottom_shade = std::nullopt;
  friend bool operator==(const ProgressSection&,
                         const ProgressSection&) = default;
};

struct AnimationLoop {
  AnimationSlot slot = AnimationSlot::kLoading;
  bool static_icon = false;
  bool reduced = false;
  bool tv = false;
  friend bool operator==(const AnimationLoop&, const AnimationLoop&) = default;
};

struct AnimationSection {
  std::uint64_t version = 0;
  bool give_way = false;
  std::vector<AnimationStart> starts;
  std::vector<AnimationLoop> loops;
  friend bool operator==(const AnimationSection&,
                         const AnimationSection&) = default;
};

enum class PlaybackPhase {
  kIdle,
  kLoading,
  kPlaying,
  kPaused,
  kBuffering,
  kEnded,
  kError
};

struct ErrorDetails {
  bool open = false;
  std::vector<ErrorRow> rows;
  friend bool operator==(const ErrorDetails&, const ErrorDetails&) = default;
};

struct ErrorPanel {
  base::ErrorCode code = base::ErrorCode::kPlayerInternal;
  bool retryable = false;
  std::optional<ErrorDetails> details = std::nullopt;
  friend bool operator==(const ErrorPanel&, const ErrorPanel&) = default;
};

struct WarningNotice {
  base::ErrorCode code = base::ErrorCode::kPlayerInternal;
  base::ErrorSeverity severity = base::ErrorSeverity::kDegraded;
  bool retryable = false;
  std::uint64_t sequence = 0;
  friend bool operator==(const WarningNotice&, const WarningNotice&) = default;
};

struct StatisticsView {
  bool holding = false;
  Micros hold_started_us = 0;
  std::optional<StatisticsCode> code;
  bool panel = false;
  friend bool operator==(const StatisticsView&,
                         const StatisticsView&) = default;
};

struct SkipView {
  bool backwards = false;
  std::int64_t seconds = 0;
  std::uint64_t sequence = 0;
  friend bool operator==(const SkipView&, const SkipView&) = default;
};

struct ModesSection {
  std::uint64_t version = 0;
  PlaybackPhase phase = PlaybackPhase::kIdle;
  bool spinner = false;
  std::optional<ErrorPanel> error;
  std::optional<WarningNotice> warning;
  std::optional<Notice> notice;
  std::optional<ConnectionLoss> reconnecting;
  bool chrome_visible = false;
  bool chrome_waiting_for_tv_input = false;
  bool live_ended = false;
  std::optional<std::int64_t> up_next_seconds;
  std::optional<StatisticsView> statistics;
  std::optional<SkipView> skip;
  bool ad_active = false;
  AdInputOwner ad_owner = AdInputOwner::kUi;
  AdSkip ad_skip = AdSkip::kNotSkippable;
  AdPhase ad_phase = AdPhase::kLoading;
  bool ad_provider_owns_skip = false;
  bool ad_show_countdown = true;
  bool ad_show_pod_position = true;
  std::int64_t ad_countdown_seconds = 0;
  std::uint32_t ad_pod_index = 0;
  std::uint32_t ad_pod_size = 0;
  PresentationMode presentation = PresentationMode::kInline;
  PresentationMode pip_restore = PresentationMode::kInline;
  bool suspended = false;
  bool captions_mirrored = false;
  bool pip_held = false;
  Layout layout = Layout::kDesktop;
  bool rtl = false;
  bool control_bar_rtl = false;
  bool touch_input = false;
  bool remote_input = false;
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
  VideoFit video_fit = VideoFit::kContain;
  VideoFillMode video_fill_mode = VideoFillMode::kSolid;
  std::string video_fill_color;
  std::optional<AspectRatio> picture_aspect_ratio;
  friend bool operator==(const ModesSection&, const ModesSection&) = default;
};

struct SizeSection {
  std::uint64_t version = 0;
  bool active = true;
  SizeMode mode = SizeMode::kFixed;
  AspectRatio ratio;
  bool latched = false;
  friend bool operator==(const SizeSection&, const SizeSection&) = default;
};

struct ViewModel {
  ControlsSection controls;
  MenuSection menu;
  SeekBarSection seek_bar;
  FocusSection focus;
  AnnouncementsSection announcements;
  ModesSection modes;
  LayoutSection layout;
  ProgressSection progress;
  AnimationSection animations;
  SizeSection size;
};

[[nodiscard]] std::vector<ControlView> DeriveControls(const UiState& state,
                                                      const UiConfig& config);
[[nodiscard]] std::vector<FocusEdges> BuildFocusEdges(
    const std::vector<ControlView>& controls, bool control_bar_rtl);
[[nodiscard]] std::vector<FocusEdges> BuildFocusEdges(
    const std::vector<ControlView>& controls, const UiState& state,
    const UiConfig& config);
[[nodiscard]] std::size_t ControlOrderIndex(
    const std::vector<std::string>& control_order, std::string_view name);
[[nodiscard]] LayoutSection PlaceLayout(
    const std::vector<ControlView>& controls, const UiState& state,
    const UiConfig& config);
[[nodiscard]] std::vector<FocusEdges> BuildLayoutFocusEdges(
    const LayoutSection& layout, const std::vector<ControlView>& controls,
    bool control_bar_rtl);
[[nodiscard]] std::optional<ControlId> NearestFocusable(
    const std::vector<ControlView>& controls, ControlId from);
[[nodiscard]] const ControlView* FindControl(
    const std::vector<ControlView>& controls, ControlId id);
[[nodiscard]] bool IsBuiltInControlName(std::string_view name);
[[nodiscard]] bool VersionsDiffer(const ViewModel& lhs, const ViewModel& rhs);
[[nodiscard]] ViewModel BuildViewModel(const UiState& state,
                                       const UiConfig& config,
                                       const ViewModel& previous);

}

#endif
