#include "umbra/ui/view_model.h"

#include <cmath>
#include <optional>
#include <variant>
#include <vector>

#include "umbra/base/error_catalogue.h"
#include "umbra/ui/animation.h"
#include "umbra/ui/error_facts.h"
#include "umbra/ui/sizing.h"
#include "umbra/ui/state.h"
#include "umbra/ui/statistics.h"
#include "umbra/ui/statistics_reduce.h"
#include "umbra/ui/types.h"

namespace umbra::ui {
namespace {

PlaybackPhase PhaseOf(const PlaybackRegion& region) {
  return static_cast<PlaybackPhase>(region.index());
}

bool SpinnerVisible(const PlaybackRegion& region) {
  if (const auto* loading = std::get_if<playback::Loading>(&region)) {
    return loading->spinner;
  }
  if (const auto* buffering = std::get_if<playback::Buffering>(&region)) {
    return buffering->spinner;
  }
  return false;
}

std::optional<ErrorPanel> ErrorOf(const PlaybackRegion& region,
                                  const UiConfig& config) {
  const auto* error = std::get_if<playback::Error>(&region);
  if (error == nullptr) {
    return std::nullopt;
  }
  const base::ErrorCatalogueEntry* entry = base::FindError(error->code);
  ErrorPanel panel{.code = error->code,
                   .retryable = entry != nullptr && entry->retryable,
                   .details = std::nullopt};
  if (config.error_details && !error->facts.empty()) {
    panel.details =
        ErrorDetails{.open = error->details_open,
                     .rows = ErrorRowsOf(error->code, error->facts)};
  }
  return panel;
}

std::optional<WarningNotice> WarningOf(const UiState& state) {
  if (!state.warning) {
    return std::nullopt;
  }
  return WarningNotice{.code = state.warning->code,
                       .severity = state.warning->severity,
                       .retryable = state.warning->retryable,
                       .sequence = state.warning->sequence};
}

std::optional<Notice> NoticeOf(const UiState& state) {
  if (!state.notice || SpinnerVisible(state.playback) ||
      PhaseOf(state.playback) == PlaybackPhase::kEnded || InAdBreak(state) ||
      MenuIsOpen(state) || InPip(state)) {
    return std::nullopt;
  }
  if (state.notice->kind == NoticeKind::kWarning &&
      state.notice->code == base::ErrorCode::kMediaCorrupt &&
      (state.media.live || !state.media.duration_known)) {
    return std::nullopt;
  }
  return state.notice;
}

std::optional<ConnectionLoss> ReconnectingOf(const UiState& state) {
  if (!state.connection_announced || !SpinnerVisible(state.playback) ||
      InAdBreak(state)) {
    return std::nullopt;
  }
  return state.connection;
}

MenuSection MenuOf(const UiState& state) {
  MenuSection section;
  section.root = state.menu_root;
  if (const auto* open = std::get_if<menu::Open>(&state.menu)) {
    if (open->plugin_root) {
      section.root = open->plugin_root;
      section.plugin = true;
    }
    section.open = true;
    section.path = open->path;
    section.highlighted = open->highlighted;
    section.category = open->category;
  }
  return section;
}

SeekBarSection SeekBarOf(const UiState& state) {
  const Media& media = state.media;
  SeekBarSection section;
  section.playhead = media.playhead;
  section.duration_us = media.duration_us;
  section.duration_known = media.duration_known;
  section.live = media.live;
  section.at_live_edge =
      media.at_live_edge &&
      (!media.seeking || media.playhead.position_us >= media.window_end_us);
  section.window_start_us = media.window_start_us;
  section.window_end_us = media.window_end_us;
  section.buffered = media.buffered;
  if (!media.live) {
    section.ad_markers = media.ad_markers;
    section.chapters = media.chapters;
  }
  if (const auto* adbreak = std::get_if<ad::Break>(&state.ad)) {
    section.ad = AdPlayback{.playhead = adbreak->playhead,
                            .duration_us = adbreak->duration_us};
  }
  if (HasLiveDvr(media)) {
    if (!section.at_live_edge) {
      section.live_offset_us =
          ClampToWindow(media, media.playhead.position_us) -
          media.window_end_us;
    } else if (media.growing_live_window) {
      section.live_offset_us = media.window_end_us - media.window_start_us;
    }
  }
  if (const auto* scrubbing = std::get_if<scrub::Scrubbing>(&state.scrub)) {
    const auto length =
        static_cast<double>(media.window_end_us - media.window_start_us);
    section.scrub = ScrubPreview{
        .fraction = scrubbing->fraction,
        .position_us =
            media.window_start_us +
            static_cast<Micros>(std::llround(scrubbing->fraction * length))};
  }
  return section;
}

FocusSection FocusOf(const UiState& state,
                     const std::vector<ControlView>& controls,
                     const UiConfig& config) {
  FocusSection section;
  if (const auto* on = std::get_if<focus::On>(&state.focus)) {
    section.target = on->target;
    section.restore = on->restore;
  } else {
    section.restore = std::get<focus::None>(state.focus).restore;
  }
  section.edges = BuildFocusEdges(controls, state, config);
  return section;
}

std::optional<StatisticsView> StatisticsOf(const UiState& state,
                                           const UiConfig& config) {
  if (!StatisticsAllowed(state, config)) {
    return std::nullopt;
  }
  const StatisticsState& statistics = state.statistics;
  StatisticsView view;
  if (statistics.hold && statistics.hold->revealed) {
    view.holding = true;
    view.hold_started_us = statistics.hold->started_us;
  }
  view.code = statistics.code;
  view.panel = statistics.panel;
  if (!view.holding && !view.code && !view.panel) {
    return std::nullopt;
  }
  return view;
}

ModesSection ModesOf(const UiState& state, const UiConfig& config) {
  ModesSection section;
  section.phase = PhaseOf(state.playback);
  section.spinner = SpinnerVisible(state.playback);
  section.error = ErrorOf(state.playback, config);
  section.warning = WarningOf(state);
  section.notice = NoticeOf(state);
  section.reconnecting = ReconnectingOf(state);
  section.live_ended = LiveEnded(state);
  if (UpNextShown(state)) {
    section.up_next_seconds = state.up_next.remaining_seconds;
  }
  section.statistics = StatisticsOf(state, config);
  if (state.skip) {
    section.skip = SkipView{
        .backwards = state.skip->backwards,
        .seconds = (state.skip->moved_us + kSkipSmallestMoveUs) / kSkipSecondUs,
        .sequence = state.skip->timer};
  }
  section.chrome_visible = ChromeVisible(state);
  section.chrome_waiting_for_tv_input =
      Is<chrome::WaitingForTvInput>(state.chrome);
  if (const auto* adbreak = std::get_if<ad::Break>(&state.ad)) {
    section.ad_active = true;
    section.ad_owner = adbreak->owner;
    section.ad_skip = adbreak->skip;
    section.ad_phase = adbreak->phase;
    section.ad_provider_owns_skip = adbreak->provider_owns_skip;
    section.ad_countdown_seconds = adbreak->countdown_seconds;
    section.ad_pod_index = adbreak->pod_index;
    section.ad_pod_size = adbreak->pod_size;
  }
  section.ad_show_countdown = config.ads_show_countdown;
  section.ad_show_pod_position = config.ads_show_pod_position;
  section.presentation =
      static_cast<PresentationMode>(state.presentation.index());
  if (const auto* pip =
          std::get_if<presentation::PictureInPicture>(&state.presentation)) {
    section.pip_restore = pip->restore;
    section.captions_mirrored = pip->captions_mirrored;
  }
  section.suspended = InPip(state);
  section.pip_held = Is<pip_request::Held>(state.pip_request);
  section.layout = config.layout;
  section.rtl = config.rtl;
  section.control_bar_rtl = config.ControlBarRtl();
  section.touch_input = state.input == InputKind::kTouch;
  section.remote_input = state.input == InputKind::kRemote;
  section.touch_play_button = config.touch_play_button;
  section.touch_picture_play_pause = config.touch_picture_play_pause;
  section.main_action_at_start = config.main_action_at_start;
  section.focus_ring = config.focus_ring;
  section.touch_menu_cover_below_px = config.touch_menu_cover_below_px;
  section.touch_menu_inset_px = config.touch_menu_inset_px;
  section.compact_replay = config.compact_replay;
  section.compact_statistics = config.compact_statistics;
  section.compact_settings_menu = config.compact_settings_menu;
  section.compact_messages = config.compact_messages;
  section.compact_reconnect_in_bar = config.compact_reconnect_in_bar;
  section.compact_reconnect_bar_bottom_px =
      config.compact_reconnect_bar_bottom_px;
  section.compact_ad_actions = config.compact_ad_actions;
  section.compact_touch_seek_captions = config.compact_touch_seek_captions;
  section.video_fit = config.video_fit;
  section.video_fill_mode = config.video_fill_mode;
  section.video_fill_color = config.video_fill_color;
  section.picture_aspect_ratio = state.picture.shown;
  return section;
}

SizeSection SizeOf(const UiState& state, const UiConfig& config) {
  const PreferredRatio preferred = PreferredAspectRatio(state, config.size);
  SizeSection section;
  section.active = Is<presentation::Inline>(state.presentation);
  section.mode = config.size.mode;
  section.ratio = preferred.ratio;
  section.latched = preferred.latched;
  return section;
}

bool TrackWokenByPointer(const UiState& state, const UiConfig& config) {
  if (!state.track_distance_px) {
    return false;
  }
  const double distance = *state.track_distance_px;
  if (config.progress_wake == ProgressWake::kProximity) {
    return distance <= static_cast<double>(config.progress_proximity_px);
  }
  return distance <= 0;
}

ProgressSection ProgressOf(const UiState& state, const UiConfig& config) {
  ProgressSection section;
  const bool present = !InAdBreak(state) && !InPip(state);
  const bool chrome = ChromeVisible(state);
  section.visible = present && !LiveOver(state) &&
                    (!state.media.live || HasLiveDvr(state.media)) &&
                    (chrome || config.controls_idle == IdleMode::kProgress);
  const bool pointerless = config.layout != Layout::kDesktop;
  bool awake = config.progress_wake == ProgressWake::kAlways ||
               Is<scrub::Scrubbing>(state.scrub) || (pointerless && chrome) ||
               TrackWokenByPointer(state, config);
  if (const auto* on = std::get_if<focus::On>(&state.focus)) {
    awake = awake || on->target == ControlId::kSeekBar;
  }
  section.awake = section.visible && awake;
  section.rest = config.progress_rest;
  section.wake = config.progress_wake;
  section.proximity_px = config.progress_proximity_px;
  section.knob = config.progress_knob;
  section.segments =
      state.media.live ? ProgressSegments::kNone : config.progress_segments;
  section.ad_marks = config.ad_marks;
  section.preview = config.progress_preview;
  section.style = config.progress_style;
  section.bottom_shade = config.bottom_shade;
  section.idle = config.controls_idle;
  section.time_mode = EffectiveTimeMode(state, config);
  section.time_toggle = !config.time_toggle.empty();
  section.time_separator = config.time_separator;
  return section;
}

template <class Section>
void Bump(Section& next, const Section& previous) {
  next.version = previous.version;
  if (!(next == previous)) {
    next.version = previous.version + 1;
  }
}

}

bool VersionsDiffer(const ViewModel& lhs, const ViewModel& rhs) {
  return lhs.controls.version != rhs.controls.version ||
         lhs.menu.version != rhs.menu.version ||
         lhs.seek_bar.version != rhs.seek_bar.version ||
         lhs.focus.version != rhs.focus.version ||
         lhs.announcements.version != rhs.announcements.version ||
         lhs.modes.version != rhs.modes.version ||
         lhs.layout.version != rhs.layout.version ||
         lhs.progress.version != rhs.progress.version ||
         lhs.animations.version != rhs.animations.version ||
         lhs.size.version != rhs.size.version;
}

ViewModel BuildViewModel(const UiState& state, const UiConfig& config,
                         const ViewModel& previous) {
  ViewModel next;
  next.controls.controls = DeriveControls(state, config);
  next.menu = MenuOf(state);
  next.seek_bar = SeekBarOf(state);
  if (config.theme_layout != nullptr) {
    next.layout = PlaceLayout(next.controls.controls, state, config);
    next.layout.spacing = config.control_spacing;
    next.layout.shadows = config.control_shadows;
    next.layout.glass = config.control_glass;
    next.layout.centre_play = config.centre_play;
    next.layout.volume_direction = config.volume_direction;
    next.layout.skip_feedback = config.skip_feedback;
    next.layout.spinner_size_px = config.spinner_size_px;
  }
  next.focus = FocusOf(state, next.controls.controls, config);
  next.announcements.queue = state.announcements;
  next.modes = ModesOf(state, config);
  next.progress = ProgressOf(state, config);
  next.animations.give_way = AnimationGivesWay(state);
  next.animations.starts = state.animations;
  next.animations.loops = RunningAnimationLoops(state, config);
  next.size = SizeOf(state, config);
  Bump(next.controls, previous.controls);
  Bump(next.menu, previous.menu);
  Bump(next.seek_bar, previous.seek_bar);
  Bump(next.focus, previous.focus);
  Bump(next.announcements, previous.announcements);
  Bump(next.modes, previous.modes);
  Bump(next.layout, previous.layout);
  Bump(next.progress, previous.progress);
  Bump(next.animations, previous.animations);
  Bump(next.size, previous.size);
  return next;
}

}
