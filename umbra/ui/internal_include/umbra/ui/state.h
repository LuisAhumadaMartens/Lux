#ifndef UMBRA_UI_STATE_H_
#define UMBRA_UI_STATE_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "umbra/base/error_catalogue.h"
#include "umbra/ui/error_facts.h"
#include "umbra/ui/statistics.h"
#include "umbra/ui/types.h"

namespace umbra::ui {

struct Playhead {
  Micros position_us = 0;
  double rate = 0;
  Micros anchor_us = 0;
  friend bool operator==(const Playhead&, const Playhead&) = default;
};

struct Media {
  bool has_source = false;
  bool paused = true;
  double volume = 1;
  bool muted = false;
  Micros duration_us = 0;
  bool duration_known = false;
  bool live = false;
  bool at_live_edge = false;
  bool growing_live_window = false;
  bool dvr_enabled = true;
  bool was_live = false;
  bool rewindable = false;
  Micros window_start_us = 0;
  Micros window_end_us = 0;
  std::vector<TimeRange> buffered;
  std::vector<AdTimelineMarker> ad_markers;
  std::vector<Chapter> chapters;
  double rate = 1;
  double resample_ratio = 1;
  bool seeking = false;
  Playhead playhead;
  std::optional<double> catch_up_nominal_rate;
  Micros value_position_us = 0;
  std::uint64_t value_timer = 0;
};

namespace playback {
struct Idle {};
struct Loading {
  bool spinner = false;
  std::uint64_t timer = 0;
};
struct Playing {};
struct Paused {};
struct Buffering {
  bool spinner = false;
  std::uint64_t timer = 0;
};
struct Ended {};
struct Error {
  base::ErrorCode code = base::ErrorCode::kPlayerInternal;
  ErrorFacts facts = {};
  bool details_open = false;
};
}

namespace chrome {
struct Shown {};
struct AutoHiding {
  Micros deadline_us = 0;
  std::uint64_t timer = 0;
};
struct Pinned {
  bool menu = false;
  bool pointer = false;
  bool scrub = false;
  bool statistics = false;
};
struct Hidden {};
struct WaitingForTvInput {};
}

namespace menu {
struct Closed {};
struct Open {
  std::shared_ptr<const MenuNode> plugin_root;
  std::vector<std::uint32_t> path;
  std::uint32_t highlighted = 0;
  std::uint32_t category = 0;
};
}

namespace ad {
struct Content {};
struct Break {
  AdInputOwner owner = AdInputOwner::kUi;
  AdSkip skip = AdSkip::kNotSkippable;
  AdPhase phase = AdPhase::kLoading;
  bool provider_owns_skip = false;
  std::int64_t countdown_seconds = 0;
  std::uint32_t pod_index = 0;
  std::uint32_t pod_size = 0;
  bool click_through = false;
  Playhead playhead;
  std::optional<Micros> duration_us;
};
}

namespace presentation {
struct Inline {};
struct Fullscreen {};
struct PictureInPicture {
  PresentationMode restore = PresentationMode::kInline;
  bool captions_mirrored = false;
  std::optional<menu::Open> menu;
  std::optional<ControlId> focus;
};
}

namespace pip_request {
struct None {};
struct Held {
  bool automatic = false;
};
}

namespace scrub {
struct Idle {};
struct Scrubbing {
  double fraction = 0;
  double last_sent = -1;
  bool outstanding = false;
  bool dragged = false;
  bool exact = true;
  std::uint64_t frame_timer = 0;
};
}

namespace focus {
struct None {
  ControlId restore = ControlId::kPlayPause;
};
struct On {
  ControlId target = ControlId::kPlayPause;
  ControlId restore = ControlId::kPlayPause;
};
}

using PlaybackRegion =
    std::variant<playback::Idle, playback::Loading, playback::Playing,
                 playback::Paused, playback::Buffering, playback::Ended,
                 playback::Error>;
using ChromeRegion =
    std::variant<chrome::Shown, chrome::AutoHiding, chrome::Pinned,
                 chrome::Hidden, chrome::WaitingForTvInput>;
using MenuRegion = std::variant<menu::Closed, menu::Open>;
using AdRegion = std::variant<ad::Content, ad::Break>;
using PresentationRegion =
    std::variant<presentation::Inline, presentation::Fullscreen,
                 presentation::PictureInPicture>;
using PipRequestRegion = std::variant<pip_request::None, pip_request::Held>;
using ScrubRegion = std::variant<scrub::Idle, scrub::Scrubbing>;
using FocusRegion = std::variant<focus::None, focus::On>;

struct CustomControl {
  ControlId id = ControlId::kFirstCustom;
  std::string name;
  std::string label_key;
  std::string icon_token;
  Slot slot = Slot::kTrailing;
  bool visible = true;
  bool enabled = true;
  std::optional<bool> pressed;
  friend bool operator==(const CustomControl&, const CustomControl&) = default;
};

struct Announcement {
  std::uint64_t sequence = 0;
  std::string key;
  std::vector<TextArg> args;
  Politeness politeness = Politeness::kPolite;
  friend bool operator==(const Announcement&, const Announcement&) = default;
};

struct Picture {
  std::optional<AspectRatio> content;
  std::optional<AspectRatio> ad;
  std::optional<AspectRatio> shown;
  bool ad_stale = false;
  friend bool operator==(const Picture&, const Picture&) = default;
};

struct TimeChoice {
  TimeMode mode = TimeMode::kElapsedTotal;
  TimeMode configured = TimeMode::kElapsedTotal;
  std::size_t position = 0;
  friend bool operator==(const TimeChoice&, const TimeChoice&) = default;
};

struct AnimationEnvironment {
  bool low_memory = false;
  bool power_saving = false;
  bool thermal = false;
  bool visible = true;
  friend bool operator==(const AnimationEnvironment&,
                         const AnimationEnvironment&) = default;
};

struct AnimationStart {
  std::uint64_t sequence = 0;
  AnimationSlot slot = AnimationSlot::kControlsShow;
  AnimationDirection direction = AnimationDirection::kForwards;
  bool mirrored = false;
  bool at_end = false;
  bool reduced = false;
  bool tv = false;
  Micros at_us = 0;
  std::optional<ControlId> control;
  std::string from;
  std::string to;
  friend bool operator==(const AnimationStart&,
                         const AnimationStart&) = default;
};

struct UpNext {
  bool available = false;
  bool cancelled = false;
  std::int64_t remaining_seconds = 0;
  std::uint64_t timer = 0;
  friend bool operator==(const UpNext&, const UpNext&) = default;
};

struct SkipRun {
  bool backwards = false;
  Micros moved_us = 0;
  std::uint64_t timer = 0;
  friend bool operator==(const SkipRun&, const SkipRun&) = default;
};

struct UiState {
  Media media;
  Picture picture;
  PlaybackRegion playback;
  ChromeRegion chrome;
  bool tv_start_pending = true;
  MenuRegion menu;
  AdRegion ad;
  PresentationRegion presentation;
  PipRequestRegion pip_request;
  ScrubRegion scrub;
  FocusRegion focus;
  std::optional<ControlId> ad_focus_return;
  std::optional<double> track_distance_px;
  std::optional<TimeChoice> time_choice;
  std::vector<CustomControl> custom;
  std::shared_ptr<const MenuNode> menu_root;
  std::vector<Announcement> announcements;
  std::optional<PlaybackWarned> warning;
  std::optional<Notice> notice;
  std::uint64_t notice_timer = 0;
  std::optional<ConnectionLoss> connection;
  bool connection_announced = false;
  std::uint64_t connection_notices = 0;
  std::optional<InputKind> input;
  bool pointer_outside_player = false;
  bool captions = false;
  bool captions_available = false;
  bool fullscreen_available = true;
  bool pip_available = false;
  bool replay_centre_placed = true;
  bool ad_volume_fits = true;
  UpNext up_next;
  std::optional<SkipRun> skip;
  StatisticsState statistics;
  AnimationEnvironment environment;
  bool system_reduced_motion = false;
  std::uint64_t late_frame_timer = 0;
  std::vector<AnimationStart> animations;
  std::uint64_t next_timer = 1;
  std::uint64_t next_announcement = 1;
  std::uint64_t next_animation = 1;
};

template <class Alternative, class... Ts>
[[nodiscard]] bool Is(const std::variant<Ts...>& region) {
  return std::holds_alternative<Alternative>(region);
}

[[nodiscard]] bool IsPlaying(const UiState& state);
[[nodiscard]] bool PlaybackControlPaused(const UiState& state);
[[nodiscard]] bool InAdBreak(const UiState& state);
[[nodiscard]] bool ChromeVisible(const UiState& state);
[[nodiscard]] bool MenuIsOpen(const UiState& state);
[[nodiscard]] bool InPip(const UiState& state);
[[nodiscard]] bool HasLiveDvr(const Media& media);
[[nodiscard]] bool CanSeek(const UiState& state);
[[nodiscard]] bool LiveEnded(const UiState& state);
[[nodiscard]] bool ReplayAvailable(const UiState& state);
[[nodiscard]] bool LiveOver(const UiState& state);
[[nodiscard]] bool UpNextShown(const UiState& state);
[[nodiscard]] bool PlaybackAvailable(const UiState& state);
[[nodiscard]] bool ProviderOwnsInput(const UiState& state);
[[nodiscard]] TimeMode EffectiveTimeMode(const UiState& state,
                                         const UiConfig& config);
[[nodiscard]] bool AnimationGivesWay(const UiState& state);
[[nodiscard]] bool AnimationVisible(const UiState& state);
[[nodiscard]] bool MotionReduced(const UiState& state, const UiConfig& config);
[[nodiscard]] Micros ExtrapolatePlayhead(const Media& media, Micros at_us);
[[nodiscard]] double NominalPlayheadRate(const Media& media);
[[nodiscard]] Micros ClampToWindow(const Media& media, Micros position_us);
[[nodiscard]] double EffectiveRate(const UiState& state);
[[nodiscard]] const std::vector<MenuNode>* MenuItems(const UiState& state,
                                                     const menu::Open& open);

}

#endif
