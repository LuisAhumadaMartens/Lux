#include "umbra/ui/reduce.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "umbra/base/error_catalogue.h"
#include "umbra/ui/animation.h"
#include "umbra/ui/effect.h"
#include "umbra/ui/flat_menu.h"
#include "umbra/ui/input.h"
#include "umbra/ui/sizing.h"
#include "umbra/ui/state.h"
#include "umbra/ui/statistics.h"
#include "umbra/ui/statistics_reduce.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace umbra::ui {
namespace {

constexpr double kAudibleVolume = 0.05;
constexpr double kRestoredVolume = 0.5;

template <class... Fs>
struct Overloaded : Fs... {
  using Fs::operator()...;
};
template <class... Fs>
Overloaded(Fs...) -> Overloaded<Fs...>;

template <class T, class V>
struct InVariant : std::false_type {};
template <class T, class... Ts>
struct InVariant<T, std::variant<Ts...>>
    : std::bool_constant<(std::is_same_v<T, Ts> || ...)> {};

template <class T>
const T* As(const Input& input) {
  if constexpr (InVariant<T, Intent>::value) {
    const auto* intent = std::get_if<Intent>(&input);
    return intent == nullptr ? nullptr : std::get_if<T>(intent);
  } else if constexpr (InVariant<T, EngineEvent>::value) {
    const auto* event = std::get_if<EngineEvent>(&input);
    return event == nullptr ? nullptr : std::get_if<T>(event);
  } else if constexpr (InVariant<T, CatalogChange>::value) {
    const auto* change = std::get_if<CatalogChange>(&input);
    return change == nullptr ? nullptr : std::get_if<T>(change);
  } else {
    return std::get_if<T>(&input);
  }
}

struct Fx {
  std::vector<Effect> effects;
  std::uint64_t next_timer = 1;

  template <class E>
  void Emit(E&& effect) {
    effects.emplace_back(std::forward<E>(effect));
  }

  std::uint64_t Arm(TimerKind kind, Micros delay_us) {
    const std::uint64_t generation = next_timer++;
    effects.emplace_back(StartTimer{
        .kind = kind, .generation = generation, .delay_us = delay_us});
    return generation;
  }
};

struct View {
  const UiState* prev = nullptr;
  const UiState* next = nullptr;
  const UiConfig* config = nullptr;
  const std::vector<ControlView>* controls = nullptr;
  Micros now_us = 0;
};

Micros MillisToMicros(std::int64_t millis) { return millis * 1000; }

Micros FractionToPosition(const Media& media, double fraction) {
  const auto length =
      static_cast<double>(media.window_end_us - media.window_start_us);
  return media.window_start_us + static_cast<Micros>(std::llround(
                                     std::clamp(fraction, 0.0, 1.0) * length));
}

bool IsActivity(const Input& input) {
  const auto* intent = std::get_if<Intent>(&input);
  if (intent == nullptr) {
    return false;
  }
  return !(std::holds_alternative<HideControls>(*intent) ||
           std::holds_alternative<PointerLeft>(*intent) ||
           std::holds_alternative<PointerLeftPlayer>(*intent) ||
           std::holds_alternative<PointerTrackDistance>(*intent) ||
           std::holds_alternative<ReportUpNext>(*intent) ||
           std::holds_alternative<ReportAdVolume>(*intent) ||
           std::holds_alternative<UseInput>(*intent) ||
           std::holds_alternative<DismissNotice>(*intent) ||
           std::holds_alternative<ShowStatisticsCode>(*intent) ||
           std::holds_alternative<EnterStatisticsCode>(*intent) ||
           std::holds_alternative<PassBack>(*intent));
}

bool Forward(bool rtl, Direction direction) {
  return direction == (rtl ? Direction::kLeft : Direction::kRight);
}

std::optional<Input> ActivateControl(const ControlView& control) {
  switch (control.id) {
    case ControlId::kPlayPause:
    case ControlId::kReplayCentre:
      return Input{Intent{TogglePlay{}}};
    case ControlId::kUpNextPlay:
      return Input{Intent{PlayNext{}}};
    case ControlId::kUpNextCancel:
      return Input{Intent{CancelUpNext{}}};
    case ControlId::kMute:
      return Input{Intent{ToggleMute{}}};
    case ControlId::kFullscreen:
      return Input{Intent{ToggleFullscreen{}}};
    case ControlId::kSettings:
      return Input{Intent{OpenMenu{}}};
    case ControlId::kCaptions:
      return Input{Intent{ToggleCaptions{}}};
    case ControlId::kHdr:
      return Input{
          Intent{SetPictureRange{.preference = control.pressed.value_or(false)
                                                   ? RangePreference::kSdr
                                                   : RangePreference::kAuto}}};
    case ControlId::kPictureInPicture:
      return Input{Intent{TogglePip{}}};
    case ControlId::kSkipAd:
      return Input{Intent{SkipAd{}}};
    case ControlId::kLive:
      return Input{Intent{SeekToLive{}}};
    case ControlId::kAdLearnMore:
      return Input{Intent{OpenAdClickThrough{}}};
    case ControlId::kSeekBar:
    case ControlId::kVolume:
      return std::nullopt;
    case ControlId::kFirstCustom:
      break;
  }
  return Input{Intent{ActivateCustom{.id = control.id}}};
}

std::optional<Input> ResolveFocused(const UiConfig& config, ControlId target,
                                    Direction direction) {
  const bool horizontal =
      direction == Direction::kLeft || direction == Direction::kRight;
  if (target == ControlId::kSeekBar && horizontal) {
    return Input{Intent{SeekSteps{
        .steps = Forward(config.ControlBarRtl(), direction) ? 1 : -1}}};
  }
  if (target == ControlId::kVolume && !horizontal) {
    return Input{
        Intent{VolumeSteps{.steps = direction == Direction::kUp ? 1 : -1}}};
  }
  return Input{Intent{MoveFocus{.direction = direction}}};
}

std::optional<Input> ResolveNavigate(const View& view, Direction direction) {
  const UiState& prev = *view.prev;
  if (MenuIsOpen(prev)) {
    return Input{Intent{MenuNavigate{.direction = direction}}};
  }
  if (const auto* on = std::get_if<focus::On>(&prev.focus)) {
    return ResolveFocused(*view.config, on->target, direction);
  }
  if (view.config->layout == Layout::kTv) {
    return Input{Intent{FocusChrome{}}};
  }
  if (direction == Direction::kLeft || direction == Direction::kRight) {
    if (!CanSeek(prev)) {
      return std::nullopt;
    }
    return Input{Intent{SeekSteps{
        .steps = Forward(view.config->ControlBarRtl(), direction) ? 1 : -1}}};
  }
  return Input{
      Intent{VolumeSteps{.steps = direction == Direction::kUp ? 1 : -1}}};
}

bool AllowedWhileSuspended(const Intent& intent) {
  return std::holds_alternative<TogglePlay>(intent) ||
         std::holds_alternative<Play>(intent) ||
         std::holds_alternative<Pause>(intent) ||
         std::holds_alternative<SeekSteps>(intent) ||
         std::holds_alternative<SeekToFraction>(intent) ||
         std::holds_alternative<SetVolume>(intent) ||
         std::holds_alternative<VolumeSteps>(intent) ||
         std::holds_alternative<ToggleMute>(intent) ||
         std::holds_alternative<PointerActivity>(intent) ||
         std::holds_alternative<UseInput>(intent) ||
         std::holds_alternative<PointerEntered>(intent) ||
         std::holds_alternative<PointerLeft>(intent) ||
         std::holds_alternative<PointerLeftPlayer>(intent) ||
         std::holds_alternative<PointerEnteredPlayer>(intent) ||
         std::holds_alternative<Back>(intent) ||
         std::holds_alternative<PassBack>(intent) ||
         std::holds_alternative<EnterPip>(intent) ||
         std::holds_alternative<ExitPip>(intent) ||
         std::holds_alternative<TogglePip>(intent) ||
         std::holds_alternative<CancelPip>(intent) ||
         std::holds_alternative<AppBackgrounded>(intent) ||
         std::holds_alternative<AppForegrounded>(intent) ||
         std::holds_alternative<PlayNext>(intent) ||
         std::holds_alternative<CancelUpNext>(intent) ||
         std::holds_alternative<ReportUpNext>(intent) ||
         std::holds_alternative<ReportAdVolume>(intent);
}

std::optional<Input> NormalizePip(const UiState& prev, const UiConfig& config,
                                  const Intent& intent) {
  const bool in_pip = InPip(prev);
  const auto* held = std::get_if<pip_request::Held>(&prev.pip_request);
  const auto cancel = [] { return std::optional<Input>(Intent{CancelPip{}}); };
  const auto enter = [] { return std::optional<Input>(Intent{EnterPip{}}); };
  const auto exit = [] { return std::optional<Input>(Intent{ExitPip{}}); };
  const bool can_enter = !in_pip && PlaybackAvailable(prev);
  if (std::holds_alternative<EnterPip>(intent)) {
    return can_enter ? enter() : std::nullopt;
  }
  if (std::holds_alternative<ExitPip>(intent)) {
    if (in_pip) {
      return exit();
    }
    return held != nullptr ? cancel() : std::nullopt;
  }
  if (std::holds_alternative<TogglePip>(intent)) {
    if (in_pip) {
      return exit();
    }
    if (held != nullptr) {
      return cancel();
    }
    return can_enter ? enter() : std::nullopt;
  }
  if (std::holds_alternative<CancelPip>(intent)) {
    return held != nullptr ? cancel() : std::nullopt;
  }
  if (std::holds_alternative<AppBackgrounded>(intent)) {
    const bool playing = !prev.media.paused;
    return config.pip_auto_enter && can_enter && playing
               ? std::optional<Input>(Input{intent})
               : std::nullopt;
  }
  return held != nullptr && held->automatic
             ? std::optional<Input>(Input{intent})
             : std::nullopt;
}

std::optional<Input> ResolveActivate(const View& view, ControlId id) {
  const ControlView* control = FindControl(*view.controls, id);
  if (control == nullptr || !control->visible || !control->enabled) {
    return std::nullopt;
  }
  if (id == ControlId::kPictureInPicture) {
    return NormalizePip(*view.prev, *view.config, Intent{TogglePip{}});
  }
  return ActivateControl(*control);
}

bool ErrorDetailsOffered(const PlaybackRegion& region, const UiConfig& config) {
  const auto* error = std::get_if<playback::Error>(&region);
  return error != nullptr && config.error_details && !error->facts.empty();
}

std::optional<Input> ResolveBack(const UiState& prev, const UiConfig& config) {
  if (ErrorDetailsOffered(prev.playback, config) &&
      std::get<playback::Error>(prev.playback).details_open) {
    return Input{Intent{ToggleErrorDetails{}}};
  }
  if (MenuIsOpen(prev)) {
    return Input{Intent{MenuBack{}}};
  }
  if ((prev.statistics.code || prev.statistics.panel) &&
      StatisticsAllowed(prev, config)) {
    return Input{Intent{CloseStatistics{}}};
  }
  if (UpNextShown(prev) && prev.up_next.remaining_seconds > 0) {
    return Input{Intent{CancelUpNext{}}};
  }
  if (ChromeVisible(prev)) {
    return Input{Intent{HideControls{}}};
  }
  return Input{Intent{PassBack{}}};
}

bool HoldCompleted(const UiState& state) {
  return state.statistics.hold && state.statistics.hold->completed;
}

std::optional<Input> NormalizeCodeKey(const StatisticsCode& code,
                                      const Intent& intent) {
  if (const auto* navigate = std::get_if<Navigate>(&intent)) {
    return Input{Intent{EnterStatisticsCode{.direction = navigate->direction,
                                            .touch = code.touch}}};
  }
  if (std::holds_alternative<Back>(intent) ||
      std::holds_alternative<FocusTraverse>(intent)) {
    return Input{Intent{CloseStatistics{}}};
  }
  return std::nullopt;
}

bool ControlEnabled(const View& view, ControlId id) {
  const ControlView* control = FindControl(*view.controls, id);
  return control != nullptr && control->enabled;
}

std::optional<Input> ResolvePress(const View& view, ControlId id) {
  if (id == ControlId::kSettings && HoldCompleted(*view.prev)) {
    return std::nullopt;
  }
  return ResolveActivate(view, id);
}

std::optional<Input> ResolveStatisticsHold(const View& view,
                                           const BeginStatisticsHold& begin) {
  if (StatisticsAllowed(*view.prev, *view.config) &&
      !view.prev->statistics.code &&
      ControlEnabled(view, ControlId::kSettings)) {
    return Input{Intent{begin}};
  }
  return begin.key ? ResolveActivate(view, ControlId::kSettings) : std::nullopt;
}

std::optional<Input> ResolveStatisticsRelease(const View& view) {
  const auto& hold = view.prev->statistics.hold;
  if (hold && hold->key && !hold->completed) {
    return ResolveActivate(view, ControlId::kSettings);
  }
  return Input{Intent{EndStatisticsHold{}}};
}

bool AllowsStatisticsCode(const View& view) {
  return StatisticsAllowed(*view.prev, *view.config) &&
         ControlEnabled(view, ControlId::kSettings);
}

bool AllowsMenuToggle(const View& view) {
  return !HoldCompleted(*view.prev) &&
         (MenuIsOpen(*view.prev) || ControlEnabled(view, ControlId::kSettings));
}

std::optional<Input> NormalizeIntent(const View& view, const Intent& intent) {
  const UiState& prev = *view.prev;
  const Input same{intent};
  const auto allow = [&same](bool allowed) {
    return allowed ? std::optional<Input>(same) : std::nullopt;
  };
  const auto control_enabled = [&view](ControlId id) {
    return ControlEnabled(view, id);
  };
  const bool can_play_pause =
      InAdBreak(prev) ||
      (PlaybackAvailable(prev) && (!LiveEnded(prev) || ReplayAvailable(prev)));
  return std::visit(
      Overloaded{
          [&](const TogglePlay&) { return allow(can_play_pause); },
          [&](const Play&) { return allow(can_play_pause); },
          [&](const Pause&) { return allow(can_play_pause); },
          [&](const SeekSteps&) {
            return allow(CanSeek(prev) && !Is<scrub::Scrubbing>(prev.scrub));
          },
          [&](const SeekToFraction&) {
            return allow(CanSeek(prev) && !Is<scrub::Scrubbing>(prev.scrub));
          },
          [&](const ScrubBegin&) { return allow(CanSeek(prev)); },
          [&](const PointerTrackDistance& track) {
            return allow(std::isfinite(track.distance_px));
          },
          [&](const CycleTimeMode&) {
            return allow(!view.config->time_toggle.empty());
          },
          [&](const PlayNext&) { return allow(UpNextShown(prev)); },
          [&](const CancelUpNext&) {
            return allow(UpNextShown(prev) &&
                         prev.up_next.remaining_seconds > 0);
          },
          [&](const EnterPip&) {
            return NormalizePip(prev, *view.config, intent);
          },
          [&](const ExitPip&) {
            return NormalizePip(prev, *view.config, intent);
          },
          [&](const TogglePip&) {
            return NormalizePip(prev, *view.config, intent);
          },
          [&](const CancelPip&) {
            return NormalizePip(prev, *view.config, intent);
          },
          [&](const AppBackgrounded&) {
            return NormalizePip(prev, *view.config, intent);
          },
          [&](const AppForegrounded&) {
            return NormalizePip(prev, *view.config, intent);
          },
          [&](const ToggleControls&) {
            return std::optional<Input>(ChromeVisible(prev)
                                            ? Input{Intent{HideControls{}}}
                                            : Input{Intent{ShowControls{}}});
          },
          [&](const Navigate& navigate) {
            return ResolveNavigate(view, navigate.direction);
          },
          [&](const Back&) { return ResolveBack(prev, *view.config); },
          [&](const ActivateFocused&) {
            if (MenuIsOpen(prev)) {
              return std::optional<Input>(Input{Intent{MenuActivate{}}});
            }
            if (const auto* on = std::get_if<focus::On>(&prev.focus)) {
              return ResolveActivate(view, on->target);
            }
            if (view.config->layout == Layout::kTv) {
              return std::optional<Input>(Input{Intent{FocusChrome{}}});
            }
            return std::optional<Input>();
          },
          [&](const Activate& activate) {
            return ResolvePress(view, activate.id);
          },
          [&](const BeginStatisticsHold& begin) {
            return ResolveStatisticsHold(view, begin);
          },
          [&](const ShowStatisticsCode&) {
            return allow(AllowsStatisticsCode(view));
          },
          [&](const EnterStatisticsCode&) {
            return allow(StatisticsAllowed(prev, *view.config));
          },
          [&](const EndStatisticsHold&) {
            return ResolveStatisticsRelease(view);
          },
          [&](const FocusControl& focus_control) {
            const ControlView* control =
                FindControl(*view.controls, focus_control.id);
            return allow(control != nullptr && control->focusable);
          },
          [&](const FocusTraverse&) { return allow(!MenuIsOpen(prev)); },
          [&](const OpenMenu&) { return allow(AllowsMenuToggle(view)); },
          [&](const MenuNavigate&) { return allow(MenuIsOpen(prev)); },
          [&](const ToggleErrorDetails&) {
            return allow(ErrorDetailsOffered(prev.playback, *view.config));
          },
          [&](const MenuBack&) { return allow(MenuIsOpen(prev)); },
          [&](const MenuActivate&) { return allow(MenuIsOpen(prev)); },
          [&](const MenuPick&) { return allow(MenuIsOpen(prev)); },
          [&](const SkipAd&) {
            return allow(control_enabled(ControlId::kSkipAd));
          },
          [&](const SeekToLive&) {
            return allow(control_enabled(ControlId::kLive));
          },
          [&](const OpenAdClickThrough&) {
            return allow(control_enabled(ControlId::kAdLearnMore));
          },
          [&](const ActivateCustom& custom) {
            const ControlView* control = FindControl(*view.controls, custom.id);
            return allow(control != nullptr && control->enabled &&
                         control->visible &&
                         control->kind == ControlKind::kCustom);
          },
          [&](const auto&) { return std::optional<Input>(same); }},
      intent);
}

std::optional<Input> Normalize(const View& view, const Input& input) {
  if (const auto* keyboard = std::get_if<KeyboardInput>(&input)) {
    if (const auto& code = view.prev->statistics.code) {
      return NormalizeCodeKey(*code, keyboard->intent);
    }
    if (!InAdBreak(*view.prev)) {
      return NormalizeIntent(view, keyboard->intent);
    }
    const bool escape = std::holds_alternative<Back>(keyboard->intent);
    if (escape) {
      if (Is<presentation::Fullscreen>(view.prev->presentation)) {
        return NormalizeIntent(view, Intent{ToggleFullscreen{}});
      }
      return std::nullopt;
    }
    const bool focus_input =
        std::holds_alternative<ActivateFocused>(keyboard->intent) ||
        std::holds_alternative<FocusTraverse>(keyboard->intent) ||
        (view.config->layout == Layout::kTv &&
         std::holds_alternative<Navigate>(keyboard->intent));
    if (focus_input) {
      return NormalizeIntent(view, keyboard->intent);
    }
    const AdKeyboardShortcuts shortcuts = view.config->ads_keyboard_shortcuts;
    if (shortcuts == AdKeyboardShortcuts::kAll) {
      return NormalizeIntent(view, keyboard->intent);
    }
    const bool media_key =
        std::holds_alternative<TogglePlay>(keyboard->intent) ||
        std::holds_alternative<Play>(keyboard->intent) ||
        std::holds_alternative<Pause>(keyboard->intent) ||
        std::holds_alternative<ToggleMute>(keyboard->intent);
    if (shortcuts == AdKeyboardShortcuts::kMediaKeysOnly && media_key) {
      return NormalizeIntent(view, keyboard->intent);
    }
    return std::nullopt;
  }
  const auto* intent = std::get_if<Intent>(&input);
  if (intent == nullptr) {
    return input;
  }
  if (InPip(*view.prev) && !AllowedWhileSuspended(*intent)) {
    return std::nullopt;
  }
  return NormalizeIntent(view, *intent);
}

void ReduceCatalog(UiState& next, const Input& input) {
  if (const auto* add = As<RegisterControl>(input)) {
    const auto exists =
        std::ranges::any_of(next.custom, [add](const CustomControl& custom) {
          return custom.name == add->name;
        });
    if (add->name.empty() || exists || IsBuiltInControlName(add->name) ||
        next.custom.size() >= kMaxCustomControls) {
      return;
    }
    CustomControl custom;
    custom.id = static_cast<ControlId>(
        static_cast<std::uint16_t>(ControlId::kFirstCustom) +
        next.custom.size());
    custom.name = add->name;
    custom.label_key = add->label_key;
    custom.icon_token = add->icon_token;
    custom.slot = add->slot;
    next.custom.push_back(std::move(custom));
  } else if (const auto* update = As<UpdateControl>(input)) {
    for (CustomControl& custom : next.custom) {
      if (custom.name == update->name) {
        custom.visible = update->visible.value_or(custom.visible);
        custom.enabled = update->enabled.value_or(custom.enabled);
        custom.pressed = update->pressed ? update->pressed : custom.pressed;
      }
    }
  } else if (const auto* menu_change = As<SetMenu>(input)) {
    next.menu_root = menu_change->root;
  }
}

void ReduceTrackPointer(UiState& next, const Input& input) {
  if (const auto* track = As<PointerTrackDistance>(input)) {
    next.track_distance_px = std::max(track->distance_px, 0.0);
  } else if (As<PointerLeft>(input) != nullptr ||
             As<PointerLeftPlayer>(input) != nullptr) {
    next.track_distance_px.reset();
  }
}

std::size_t NextTimePosition(const std::vector<TimeMode>& cycle,
                             const std::optional<TimeChoice>& choice,
                             TimeMode current) {
  if (choice && choice->position < cycle.size() &&
      cycle[choice->position] == current) {
    return (choice->position + 1) % cycle.size();
  }
  const auto found = std::ranges::find(cycle, current);
  if (found == cycle.end()) {
    return 0;
  }
  return (static_cast<std::size_t>(found - cycle.begin()) + 1) % cycle.size();
}

void ReduceTimeChoice(UiState& next, const UiState& prev,
                      const UiConfig& config, const Input& input) {
  if (As<CycleTimeMode>(input) != nullptr && !config.time_toggle.empty()) {
    const std::size_t position = NextTimePosition(
        config.time_toggle, prev.time_choice, EffectiveTimeMode(prev, config));
    next.time_choice = TimeChoice{.mode = config.time_toggle[position],
                                  .configured = config.time_mode,
                                  .position = position};
  } else if (next.time_choice &&
             next.time_choice->configured != config.time_mode) {
    next.time_choice.reset();
  }
}

void AnchorPlayhead(Media& media, Micros position_us, Micros at_us) {
  media.playhead = Playhead{.position_us = ClampToWindow(media, position_us),
                            .rate = NominalPlayheadRate(media),
                            .anchor_us = at_us};
  media.catch_up_nominal_rate.reset();
}

void JumpTo(Media& media, Micros position_us, Micros now_us) {
  AnchorPlayhead(media, position_us, now_us);
  media.value_position_us = media.playhead.position_us;
}

void ApplyVolume(Media& media, double volume, Fx& fx) {
  const double clamped = std::round(std::clamp(volume, 0.0, 1.0) * 1000) / 1000;
  if (clamped != media.volume) {
    media.volume = clamped;
    fx.Emit(PlayerSetVolume{.volume = clamped});
  }
  if (clamped > 0 && media.muted) {
    media.muted = false;
    fx.Emit(PlayerSetMuted{.muted = false});
  }
}

void ToggleSound(Media& media, Fx& fx) {
  const bool silent = media.muted || media.volume <= 0;
  if (silent && media.volume < kAudibleVolume) {
    ApplyVolume(media, kRestoredVolume, fx);
    return;
  }
  media.muted = !silent;
  fx.Emit(PlayerSetMuted{.muted = media.muted});
}

void SeekTo(Media& media, Micros target_us, Micros now_us, bool precise,
            Fx& fx) {
  JumpTo(media, target_us, now_us);
  media.seeking = true;
  fx.Emit(PlayerSeek{.position_us = media.playhead.position_us,
                     .precise = precise});
}

void ReducePlayIntent(Media& media, const View& view, const Input& input,
                      Fx& fx) {
  const bool was_paused = PlaybackControlPaused(*view.prev);
  std::optional<bool> paused;
  if (As<TogglePlay>(input) != nullptr) {
    paused = !was_paused;
  } else if (As<Play>(input) != nullptr) {
    paused = false;
  } else if (As<Pause>(input) != nullptr) {
    paused = true;
  }
  if (!paused || *paused == was_paused) {
    return;
  }
  if (InAdBreak(*view.prev)) {
    if (*paused) {
      fx.Emit(AdPauseRequested{});
    } else {
      fx.Emit(AdResumeRequested{});
    }
    return;
  }
  media.paused = *paused;
  if (*paused) {
    fx.Emit(PlayerPause{});
  } else {
    fx.Emit(PlayerPlay{});
  }
  if (!*paused && Is<playback::Ended>(view.prev->playback)) {
    JumpTo(media, media.window_start_us, view.now_us);
  }
}

void ResumeAfterSeek(Media& media, const View& view, const Input& input,
                     Fx& fx) {
  const bool sought = As<SeekSteps>(input) != nullptr ||
                      As<SeekToFraction>(input) != nullptr ||
                      As<ScrubEnd>(input) != nullptr;
  if (sought && media.paused && Is<playback::Ended>(view.prev->playback) &&
      !InAdBreak(*view.prev) &&
      media.playhead.position_us < media.window_end_us) {
    media.paused = false;
    fx.Emit(PlayerPlay{});
  }
}

void ReduceMediaIntent(Media& media, const View& view, const Input& input,
                       Fx& fx) {
  const Micros now = view.now_us;
  const UiConfig& config = *view.config;
  ReducePlayIntent(media, view, input, fx);
  if (const auto* steps = As<SeekSteps>(input)) {
    const Micros current = ExtrapolatePlayhead(media, now);
    SeekTo(media,
           current + (steps->steps * MillisToMicros(config.seek_step_ms)), now,
           config.default_seek_mode == DefaultSeekMode::kAccurate, fx);
  } else if (const auto* fraction = As<SeekToFraction>(input)) {
    SeekTo(media, FractionToPosition(media, fraction->fraction), now,
           config.default_seek_mode == DefaultSeekMode::kAccurate, fx);
  } else if (As<ScrubEnd>(input) != nullptr) {
    if (const auto* scrubbing =
            std::get_if<scrub::Scrubbing>(&view.prev->scrub)) {
      SeekTo(media, FractionToPosition(media, scrubbing->fraction), now,
             scrubbing->dragged ||
                 config.default_seek_mode == DefaultSeekMode::kAccurate,
             fx);
    }
  } else if (const auto* volume = As<SetVolume>(input)) {
    ApplyVolume(media, volume->volume, fx);
  } else if (const auto* volume_steps = As<VolumeSteps>(input)) {
    ApplyVolume(media,
                media.volume + (volume_steps->steps * config.volume_step), fx);
  } else if (As<ToggleMute>(input) != nullptr) {
    ToggleSound(media, fx);
  } else if (As<ToggleCaptions>(input) != nullptr) {
    fx.Emit(PlayerToggleCaptions{});
  } else if (const auto* picture_range = As<SetPictureRange>(input)) {
    std::string_view item_id;
    switch (picture_range->preference) {
      case RangePreference::kAuto:
        item_id = "picture:auto";
        break;
      case RangePreference::kHdr:
        item_id = "picture:hdr";
        break;
      case RangePreference::kSdr:
        item_id = "picture:sdr";
        break;
    }
    fx.Emit(MenuChoice{.item_id = std::string(item_id)});
  } else if (As<SeekToLive>(input) != nullptr) {
    fx.Emit(PlayerSeekToLive{});
  }
  ResumeAfterSeek(media, view, input, fx);
}

Media ResetMedia(const Media& previous, bool paused, bool has_source,
                 Micros now_us) {
  Media media;
  media.has_source = has_source;
  media.paused = paused;
  media.volume = previous.volume;
  media.muted = previous.muted;
  media.rate = previous.rate;
  media.resample_ratio = previous.resample_ratio;
  media.playhead.anchor_us = now_us;
  return media;
}

void CatchUpPlayhead(Media& media, Micros gap_us, Micros now_us) {
  const double nominal = NominalPlayheadRate(media);
  const double slowed =
      nominal * (1.0 - (static_cast<double>(gap_us) /
                        static_cast<double>(kPlayheadCatchUpSpanUs)));
  media.playhead = Playhead{.position_us = ExtrapolatePlayhead(media, now_us),
                            .rate = slowed,
                            .anchor_us = now_us};
  media.catch_up_nominal_rate = nominal;
}

void ReduceTimeUpdate(Media& media, const View& view,
                      const TimeUpdate& update) {
  if (media.seeking || Is<scrub::Scrubbing>(view.prev->scrub)) {
    return;
  }
  const Micros now = view.now_us;
  const Micros at = update.anchor_us > 0 ? update.anchor_us : now;
  const double nominal = NominalPlayheadRate(media);
  const auto reported_now = ClampToWindow(
      media, update.position_us +
                 static_cast<Micros>(
                     std::llround(nominal * static_cast<double>(now - at))));
  const Micros ahead = ExtrapolatePlayhead(media, now) - reported_now;
  const bool steady =
      nominal > 0 && ahead > 0 && ahead <= kPlayheadCatchUpLimitUs;
  if (media.catch_up_nominal_rate && steady) {
    return;
  }
  const Micros expected = ExtrapolatePlayhead(media, at);
  const Micros drift = update.position_us > expected
                           ? update.position_us - expected
                           : expected - update.position_us;
  if (!media.catch_up_nominal_rate && drift <= kPlayheadToleranceUs) {
    return;
  }
  if (steady && update.position_us < expected) {
    CatchUpPlayhead(media, ahead, now);
    return;
  }
  AnchorPlayhead(media, update.position_us, at);
  media.value_position_us = ExtrapolatePlayhead(media, now);
}

std::vector<AdTimelineMarker> NormaliseAdMarkers(
    std::vector<AdTimelineMarker> markers) {
  for (AdTimelineMarker& marker : markers) {
    marker.start_us = std::max<Micros>(marker.start_us, 0);
    marker.duration_us =
        marker.range ? std::max<Micros>(marker.duration_us, 0) : 0;
  }
  std::ranges::stable_sort(markers, {}, &AdTimelineMarker::start_us);
  return markers;
}

constexpr std::size_t kMaximumChapters = 256;

std::vector<Chapter> NormaliseChapters(std::vector<Chapter> chapters) {
  const auto empty = [](const Chapter& chapter) {
    return chapter.start_us < 0 || chapter.end_us <= chapter.start_us;
  };
  std::erase_if(chapters, empty);
  std::ranges::stable_sort(chapters, {}, &Chapter::start_us);
  for (std::size_t index = 1; index < chapters.size(); ++index) {
    chapters[index - 1].end_us =
        std::min(chapters[index - 1].end_us, chapters[index].start_us);
  }
  std::erase_if(chapters, empty);
  if (chapters.size() > kMaximumChapters) {
    chapters.resize(kMaximumChapters);
  }
  return chapters;
}

Micros AdPosition(const ad::Break& adbreak, Micros now_us) {
  const Playhead& head = adbreak.playhead;
  const auto elapsed = static_cast<double>(now_us - head.anchor_us);
  const Micros position =
      head.position_us + static_cast<Micros>(std::llround(head.rate * elapsed));
  return std::clamp<Micros>(
      position, 0,
      adbreak.duration_us.value_or(std::numeric_limits<Micros>::max()));
}

void AnchorAd(ad::Break& adbreak, Micros position_us, Micros now_us) {
  adbreak.playhead = {.position_us = position_us,
                      .rate = adbreak.phase == AdPhase::kPlaying ? 1.0 : 0.0,
                      .anchor_us = now_us};
}

void ReduceDuration(Media& media, const DurationChanged& changed) {
  media.duration_us = std::max<Micros>(changed.duration_us, 0);
  media.duration_known = true;
  media.live = changed.live;
  if (!changed.live) {
    media.at_live_edge = false;
    media.growing_live_window = false;
    media.window_start_us = 0;
    media.window_end_us = media.duration_us;
  }
  media.playhead.position_us = ClampToWindow(media, media.playhead.position_us);
  media.value_position_us = ClampToWindow(media, media.value_position_us);
}

void EndCatchUp(Media& media, Micros now_us) {
  if (media.catch_up_nominal_rate) {
    AnchorPlayhead(media, ExtrapolatePlayhead(media, now_us), now_us);
  }
}

void ReduceMediaEvent(Media& media, const View& view, const Input& input) {
  if (const auto* load = As<LoadStarted>(input)) {
    media = ResetMedia(media, load->paused, true, view.now_us);
  } else if (const auto* cleared = As<SourceCleared>(input)) {
    media = ResetMedia(media, cleared->paused, false, view.now_us);
  } else if (As<PlaybackStarted>(input) != nullptr) {
    media.paused = false;
  } else if (As<PlaybackPaused>(input) != nullptr ||
             As<PlayRejected>(input) != nullptr ||
             As<PlaybackEnded>(input) != nullptr) {
    media.paused = true;
  } else if (As<Seeking>(input) != nullptr) {
    media.seeking = true;
  } else if (const auto* seeked = As<Seeked>(input)) {
    media.seeking = false;
    JumpTo(media, seeked->position_us, view.now_us);
  } else if (const auto* update = As<TimeUpdate>(input)) {
    ReduceTimeUpdate(media, view, *update);
  } else if (const auto* duration = As<DurationChanged>(input)) {
    EndCatchUp(media, view.now_us);
    ReduceDuration(media, *duration);
  } else if (const auto* edge = As<LiveEdgeChanged>(input)) {
    media.at_live_edge = edge->at_live_edge;
  } else if (const auto* seekable = As<SeekableChanged>(input)) {
    EndCatchUp(media, view.now_us);
    media.growing_live_window = seekable->growing_live_window;
    media.dvr_enabled = seekable->dvr_enabled;
    media.window_start_us = seekable->start_us;
    media.window_end_us = std::max(seekable->start_us, seekable->end_us);
  } else if (const auto* buffered = As<BufferedChanged>(input)) {
    media.buffered = buffered->ranges;
  } else if (const auto* markers = As<AdMarkersChanged>(input)) {
    media.ad_markers = NormaliseAdMarkers(markers->markers);
  } else if (const auto* chapters = As<ChaptersChanged>(input)) {
    media.chapters = NormaliseChapters(chapters->chapters);
  } else if (const auto* volume = As<VolumeChanged>(input)) {
    media.volume = std::clamp(volume->volume, 0.0, 1.0);
    media.muted = volume->muted;
  } else if (const auto* rate = As<RateChanged>(input)) {
    media.rate = std::max(rate->rate, 0.0);
    media.resample_ratio = std::max(rate->resample_ratio, 0.0);
  } else if (const auto* timer = As<TimerFired>(input)) {
    if (timer->kind == TimerKind::kValueText &&
        timer->generation == media.value_timer) {
      media.value_position_us = ExtrapolatePlayhead(media, view.now_us);
      media.value_timer = 0;
    }
  }
}

Media ReduceMedia(const Media& previous, const Input& input, const View& view,
                  Fx& fx) {
  Media media = previous;
  ReduceMediaIntent(media, view, input, fx);
  ReduceMediaEvent(media, view, input);
  if (media.live) {
    media.was_live = true;
    media.rewindable = HasLiveDvr(media);
  }
  return media;
}

PlaybackRegion EnterLoading(const View& view, Fx& fx) {
  return playback::Loading{
      .spinner = false,
      .timer = fx.Arm(TimerKind::kSpinner,
                      MillisToMicros(view.config->spinner_delay_ms))};
}

PlaybackRegion EnterBuffering(const View& view, Fx& fx) {
  return playback::Buffering{
      .spinner = false,
      .timer = fx.Arm(TimerKind::kSpinner,
                      MillisToMicros(view.config->spinner_delay_ms))};
}

PlaybackRegion WithSpinner(const PlaybackRegion& region,
                           std::uint64_t generation) {
  if (const auto* loading = std::get_if<playback::Loading>(&region);
      loading != nullptr && loading->timer == generation) {
    return playback::Loading{.spinner = true, .timer = loading->timer};
  }
  if (const auto* buffering = std::get_if<playback::Buffering>(&region);
      buffering != nullptr && buffering->timer == generation) {
    return playback::Buffering{.spinner = true, .timer = buffering->timer};
  }
  return region;
}

bool WaitingForData(const PlaybackRegion& region) {
  return Is<playback::Loading>(region) || Is<playback::Buffering>(region);
}

bool IdleWithSource(const PlaybackRegion& region, const Media& media) {
  return Is<playback::Idle>(region) && media.has_source;
}

bool CanPlayFrom(const PlaybackRegion& region, const Media& media) {
  return WaitingForData(region) || IdleWithSource(region, media);
}

bool CanStartPlaybackFrom(const PlaybackRegion& region, const Media& media) {
  return CanPlayFrom(region, media) || Is<playback::Paused>(region) ||
         Is<playback::Ended>(region);
}

PlaybackRegion ReduceLoadStarted(const PlaybackRegion& region, const View& view,
                                 const LoadStarted& load, Fx& fx) {
  if (!load.loading) {
    return playback::Idle{};
  }
  return Is<playback::Loading>(region) ? region : EnterLoading(view, fx);
}

PlaybackRegion ReduceWaiting(const PlaybackRegion& region, const View& view,
                             Fx& fx) {
  if (IdleWithSource(region, view.next->media)) {
    return EnterLoading(view, fx);
  }
  if (Is<playback::Playing>(region) && !view.next->media.paused) {
    return EnterBuffering(view, fx);
  }
  return region;
}

PlaybackRegion ReducePlaybackEvent(const PlaybackRegion& region,
                                   const View& view, const Input& input,
                                   Fx& fx) {
  const bool paused = view.next->media.paused;
  if (const auto* load = As<LoadStarted>(input)) {
    return ReduceLoadStarted(region, view, *load, fx);
  }
  if (As<SourceCleared>(input) != nullptr) {
    return playback::Idle{};
  }
  if (As<ToggleErrorDetails>(input) != nullptr &&
      ErrorDetailsOffered(region, *view.config)) {
    playback::Error toggled = std::get<playback::Error>(region);
    toggled.details_open = !toggled.details_open;
    return toggled;
  }
  if (const auto* failed = As<PlaybackFailed>(input)) {
    return playback::Error{.code = failed->code, .facts = failed->facts};
  }
  if (As<PlaybackEnded>(input) != nullptr && !Is<playback::Idle>(region) &&
      !Is<playback::Error>(region)) {
    return playback::Ended{};
  }
  if (As<CanPlay>(input) != nullptr && CanPlayFrom(region, view.next->media)) {
    return paused ? PlaybackRegion{playback::Paused{}}
                  : PlaybackRegion{playback::Playing{}};
  }
  if (As<PlaybackStarted>(input) != nullptr &&
      CanStartPlaybackFrom(region, view.next->media)) {
    return playback::Playing{};
  }
  if (As<Waiting>(input) != nullptr) {
    return ReduceWaiting(region, view, fx);
  }
  if (const auto* timer = As<TimerFired>(input);
      timer != nullptr && timer->kind == TimerKind::kSpinner) {
    return WithSpinner(region, timer->generation);
  }
  return region;
}

PlaybackRegion ReducePlayback(const PlaybackRegion& region, const View& view,
                              const Input& input, Fx& fx) {
  PlaybackRegion next = ReducePlaybackEvent(region, view, input, fx);
  const bool was_paused = view.prev->media.paused;
  const bool paused = view.next->media.paused;
  if (was_paused == paused) {
    return next;
  }
  if (!paused && (Is<playback::Paused>(next) || Is<playback::Ended>(next))) {
    return playback::Playing{};
  }
  if (!paused && Is<playback::Idle>(next) && view.next->media.has_source) {
    return EnterLoading(view, fx);
  }
  if (paused &&
      (Is<playback::Playing>(next) || Is<playback::Buffering>(next))) {
    return playback::Paused{};
  }
  return next;
}

AdRegion ReduceAd(const AdRegion& region, const Input& input, Micros now_us) {
  if (const auto* started = As<AdBreakStarted>(input)) {
    return ad::Break{
        .owner = started->owner,
        .skip = started->skippable ? AdSkip::kWaiting : AdSkip::kNotSkippable,
        .phase = AdPhase::kLoading,
        .provider_owns_skip = started->provider_owns_skip,
        .countdown_seconds = started->countdown_seconds,
        .pod_index = started->pod_index,
        .pod_size = started->pod_size,
        .click_through = started->click_through,
        .playhead = {},
        .duration_us = std::nullopt};
  }
  if (As<AdBreakEnded>(input) != nullptr) {
    return ad::Content{};
  }
  const auto* adbreak = std::get_if<ad::Break>(&region);
  if (adbreak == nullptr) {
    return region;
  }
  ad::Break next = *adbreak;
  if (const auto* progress = As<AdProgressChanged>(input)) {
    next.duration_us = progress->duration_us;
    next.playhead.rate = 0;
    next.playhead.position_us = progress->position_us;
    AnchorAd(next, AdPosition(next, now_us), now_us);
  } else if (As<AdSkipAvailable>(input) != nullptr) {
    if (next.skip == AdSkip::kWaiting) {
      next.skip = AdSkip::kAvailable;
    }
  } else if (const auto* countdown = As<AdCountdownChanged>(input)) {
    next.countdown_seconds =
        std::max<std::int64_t>(0, countdown->remaining_seconds);
  } else if (As<AdPlaybackStarted>(input) != nullptr ||
             As<AdPlaybackResumed>(input) != nullptr ||
             As<AdBufferingEnded>(input) != nullptr) {
    next.phase = AdPhase::kPlaying;
  } else if (As<AdPlaybackPaused>(input) != nullptr) {
    next.phase = AdPhase::kPaused;
  } else if (As<AdBufferingStarted>(input) != nullptr) {
    next.phase = AdPhase::kBuffering;
  }
  if (next.phase != adbreak->phase) {
    AnchorAd(next, AdPosition(*adbreak, now_us), now_us);
  }
  return next;
}

void SendDragSeek(scrub::Scrubbing& scrubbing, const Media& media, Fx& fx) {
  scrubbing.last_sent = scrubbing.fraction;
  scrubbing.outstanding = true;
  fx.Emit(
      PlayerSeek{.position_us = FractionToPosition(media, scrubbing.fraction),
                 .precise = scrubbing.exact});
}

ScrubRegion ReduceScrub(const ScrubRegion& region, const View& view,
                        const Input& input, Fx& fx) {
  const Media& media = view.next->media;
  if (const auto* begin = As<ScrubBegin>(input)) {
    return scrub::Scrubbing{
        .fraction = std::clamp(begin->fraction, 0.0, 1.0),
        .exact = view.config->drag_seek_mode == DragSeekMode::kAccurate};
  }
  const auto* current = std::get_if<scrub::Scrubbing>(&region);
  if (current == nullptr) {
    return region;
  }
  scrub::Scrubbing scrubbing = *current;
  if (As<ScrubEnd>(input) != nullptr || As<ScrubCancel>(input) != nullptr ||
      As<LoadStarted>(input) != nullptr ||
      As<SourceCleared>(input) != nullptr ||
      As<PlaybackFailed>(input) != nullptr) {
    return scrub::Idle{};
  }
  if (const auto* move = As<ScrubMove>(input)) {
    const double fraction = std::clamp(move->fraction, 0.0, 1.0);
    if (fraction == scrubbing.fraction) {
      return region;
    }
    scrubbing.dragged = true;
    scrubbing.fraction = fraction;
    if (!scrubbing.outstanding && scrubbing.frame_timer == 0) {
      SendDragSeek(scrubbing, media, fx);
    }
  } else if (As<Seeked>(input) != nullptr && scrubbing.outstanding) {
    scrubbing.outstanding = false;
    scrubbing.frame_timer = fx.Arm(TimerKind::kDragFrame, kDragFrameHoldUs);
  } else if (const auto* timer = As<TimerFired>(input);
             timer != nullptr && timer->kind == TimerKind::kDragFrame &&
             timer->generation == scrubbing.frame_timer) {
    scrubbing.frame_timer = 0;
    if (scrubbing.last_sent != scrubbing.fraction) {
      SendDragSeek(scrubbing, media, fx);
    }
  }
  return scrubbing;
}

bool HoldsPlayback(const ScrubRegion& region) {
  const auto* scrubbing = std::get_if<scrub::Scrubbing>(&region);
  return scrubbing != nullptr && scrubbing->dragged && scrubbing->exact;
}

MenuRegion CloseOrPop(const menu::Open& open) {
  if (open.path.empty()) {
    return menu::Closed{};
  }
  menu::Open popped = open;
  popped.highlighted = popped.path.back();
  popped.path.pop_back();
  return popped;
}

MenuRegion EnterSubmenu(const menu::Open& open, const MenuNode& item) {
  if (item.disabled || item.kind != MenuItemKind::kSubmenu ||
      item.children.empty()) {
    return open;
  }
  menu::Open entered = open;
  entered.path.push_back(open.highlighted);
  entered.highlighted = 0;
  return entered;
}

bool ShowsColumns(const UiConfig& config, const menu::Open& open) {
  return config.list_menu && !open.plugin_root;
}

std::uint32_t SelectedChild(const MenuNode& node) {
  const auto found =
      std::ranges::find(node.children, true, &MenuNode::selected);
  return found == node.children.end()
             ? 0
             : static_cast<std::uint32_t>(found - node.children.begin());
}

MenuRegion EnterCategory(const menu::Open& open,
                         const std::vector<MenuNode>& categories) {
  if (open.category >= categories.size()) {
    return open;
  }
  const MenuNode& category = categories[open.category];
  if (category.kind != MenuItemKind::kSubmenu || category.children.empty()) {
    return open;
  }
  menu::Open entered = open;
  entered.path = {open.category};
  entered.highlighted = SelectedChild(category);
  return entered;
}

MenuRegion ActivateMenuItem(const menu::Open& open, const MenuNode& item,
                            const UiConfig& config, Fx& fx) {
  if (item.disabled) {
    return open;
  }
  if (item.kind == MenuItemKind::kSubmenu) {
    if (ShowsColumns(config, open) && open.path.empty()) {
      menu::Open shown = open;
      shown.category = open.highlighted;
      return shown;
    }
    MenuRegion entered = EnterSubmenu(open, item);
    if (ShowsFlat(config, open)) {
      std::get<menu::Open>(entered).highlighted = SelectedChild(item);
    }
    return entered;
  }
  if (open.plugin_root) {
    fx.Emit(PluginChoice{.panel_id = open.plugin_root->id, .item_id = item.id});
  } else {
    fx.Emit(MenuChoice{.item_id = item.id});
  }
  const bool stays =
      config.themed_menu && !open.plugin_root && !open.path.empty();
  if (item.kind == MenuItemKind::kChoice && !stays) {
    return menu::Closed{};
  }
  return open;
}

menu::Open ColumnHolding(const menu::Open& open, const MenuNode& root,
                         const MenuPick& pick) {
  menu::Open column = open;
  const MenuNode* const item = pick.presented_item.get();
  if (pick.index < root.children.size() && &root.children[pick.index] == item) {
    column.path.clear();
  } else if (open.category < root.children.size()) {
    const std::vector<MenuNode>& choices =
        root.children[open.category].children;
    if (pick.index < choices.size() && &choices[pick.index] == item) {
      column.path = {open.category};
    }
  }
  return column;
}

bool SameSegment(const std::vector<MenuNode>& items, std::uint32_t first,
                 std::uint32_t second) {
  return !items[first].group.empty() &&
         items[first].group == items[second].group;
}

std::uint32_t NextLine(const std::vector<MenuNode>& items, std::uint32_t from,
                       bool down) {
  const auto count = static_cast<std::uint32_t>(items.size());
  const std::uint32_t step = down ? 1 : count - 1;
  std::uint32_t found = from;
  do {
    found = (found + step) % count;
  } while (found != from && SameSegment(items, from, found));
  if (items[found].group.empty()) {
    return found;
  }
  std::uint32_t first = found;
  while (first > 0 && SameSegment(items, found, first - 1)) {
    --first;
  }
  for (std::uint32_t index = first;
       index < count && SameSegment(items, found, index); ++index) {
    if (items[index].selected) {
      return index;
    }
  }
  return first;
}

bool OnFirstFlatPage(const View& view, const menu::Open& open) {
  return ShowsFlat(*view.config, open) && view.next->menu_root != nullptr &&
         OnFlatFirstPage(open, *view.next->menu_root);
}

MenuRegion NavigateMenu(const menu::Open& open, const View& view,
                        const std::vector<MenuNode>& items,
                        Direction direction) {
  if (OnFirstFlatPage(view, open)) {
    return FlatMoved(open, *view.next->menu_root, *view.config, direction);
  }
  menu::Open moved = open;
  const std::uint32_t at = open.highlighted;
  const bool forward = Forward(view.config->rtl, direction);
  if (direction == Direction::kDown || direction == Direction::kUp) {
    moved.highlighted = NextLine(items, at, direction == Direction::kDown);
  } else if (forward && at + 1 < items.size() &&
             SameSegment(items, at, at + 1)) {
    moved.highlighted = at + 1;
  } else if (!forward && at > 0 && SameSegment(items, at, at - 1)) {
    moved.highlighted = at - 1;
  } else if (forward && !items[at].group.empty()) {
    return open;
  } else if (ShowsColumns(*view.config, open) && open.path.empty()) {
    return Forward(view.config->rtl, direction) ? EnterCategory(open, items)
                                                : MenuRegion{open};
  } else if (Forward(view.config->rtl, direction)) {
    return EnterSubmenu(open, items[open.highlighted]);
  } else {
    return CloseOrPop(open);
  }
  return moved;
}

std::optional<std::uint32_t> IndexOfItem(const std::vector<MenuNode>& items,
                                         const std::string& id) {
  const auto found = std::ranges::find(items, id, &MenuNode::id);
  if (found == items.end()) {
    return std::nullopt;
  }
  return static_cast<std::uint32_t>(found - items.begin());
}

MenuRegion FollowMenuItems(const menu::Open& open, const MenuNode* before,
                           const MenuNode* after) {
  menu::Open followed;
  for (const std::uint32_t index : open.path) {
    if (index >= before->children.size()) {
      return open;
    }
    const MenuNode& entered = before->children[index];
    const std::optional<std::uint32_t> moved =
        IndexOfItem(after->children, entered.id);
    if (!moved.has_value() ||
        after->children[*moved].kind != MenuItemKind::kSubmenu ||
        after->children[*moved].disabled) {
      return menu::Closed{};
    }
    followed.path.push_back(*moved);
    before = &entered;
    after = &after->children[*moved];
  }
  if (after->children.empty()) {
    return menu::Closed{};
  }
  followed.category = followed.path.empty() ? 0 : followed.path.front();
  followed.highlighted = std::min(
      open.highlighted, static_cast<std::uint32_t>(after->children.size() - 1));
  if (open.highlighted < before->children.size()) {
    const std::optional<std::uint32_t> moved =
        IndexOfItem(after->children, before->children[open.highlighted].id);
    if (moved.has_value()) {
      followed.highlighted = *moved;
    }
  }
  return followed;
}

MenuRegion FollowMenuItems(const MenuRegion& region, const UiState& previous,
                           const UiState& next, const UiConfig& config) {
  const auto* open = std::get_if<menu::Open>(&region);
  if (open == nullptr || open->plugin_root ||
      previous.menu_root == next.menu_root || previous.menu_root == nullptr ||
      next.menu_root == nullptr) {
    return region;
  }
  MenuRegion followed =
      FollowMenuItems(*open, previous.menu_root.get(), next.menu_root.get());
  auto* page = std::get_if<menu::Open>(&followed);
  const std::vector<MenuNode>& before = previous.menu_root->children;
  if (page != nullptr && page->path.empty() && open->category < before.size()) {
    page->category =
        IndexOfItem(next.menu_root->children, before[open->category].id)
            .value_or(0);
  }
  if (page != nullptr && ShowsFlat(config, *page)) {
    *page = FlatSettled(*page, *previous.menu_root, *next.menu_root);
  }
  return followed;
}

MenuRegion ShowPluginPanel(const MenuRegion& region, const UiState& state,
                           const OpenPluginPanel& panel) {
  const auto& root = panel.root;
  if (InAdBreak(state) || InPip(state) || !root || root->id.empty() ||
      root->label_key.empty() || root->children.empty()) {
    return region;
  }
  menu::Open root_page{
      .plugin_root = root, .path = {}, .highlighted = 0, .category = 0};
  const auto* open = std::get_if<menu::Open>(&region);
  if (open == nullptr || !open->plugin_root ||
      open->plugin_root->id != root->id) {
    return root_page;
  }
  MenuRegion followed =
      FollowMenuItems(*open, open->plugin_root.get(), root.get());
  auto* page = std::get_if<menu::Open>(&followed);
  if (page == nullptr) {
    return root_page;
  }
  page->plugin_root = root;
  const auto* items = MenuItems(state, *page);
  if (items == nullptr || items->empty()) {
    return root_page;
  }
  if (page->highlighted >= items->size()) {
    page->highlighted = 0;
  }
  return followed;
}

MenuRegion ToggledMenu(const MenuRegion& region, const menu::Open* open,
                       const View& view, const std::vector<MenuNode>* items,
                       const OpenMenu& toggle) {
  const std::vector<MenuNode>* presented =
      open != nullptr && OnFirstFlatPage(view, *open)
          ? &view.next->menu_root->children
          : items;
  if (toggle.presented_page && &toggle.presented_page->children != presented) {
    return region;
  }
  const bool has_items = view.next->menu_root != nullptr &&
                         !view.next->menu_root->children.empty();
  if (open != nullptr || !has_items) {
    return menu::Closed{};
  }
  if (ShowsFlat(*view.config, menu::Open{})) {
    return FlatLanded(menu::Open{}, *view.next->menu_root, 0);
  }
  return menu::Open{};
}

MenuRegion PickMenuItem(const MenuRegion& region, const menu::Open& open,
                        const View& view, const std::vector<MenuNode>* items,
                        const MenuPick& pick, Fx& fx) {
  menu::Open picked = open;
  if (OnFirstFlatPage(view, picked)) {
    const std::optional<menu::Open> placed =
        FlatPicked(picked, *view.next->menu_root, pick);
    if (!placed.has_value()) {
      return region;
    }
    picked = *placed;
    items = MenuItems(*view.next, picked);
  } else if (pick.section.has_value()) {
    return region;
  }
  if (pick.presented_item && ShowsColumns(*view.config, picked) &&
      view.next->menu_root) {
    picked = ColumnHolding(picked, *view.next->menu_root, pick);
    items = MenuItems(*view.next, picked);
  }
  if (items == nullptr || pick.index >= items->size() ||
      (pick.presented_item &&
       pick.presented_item.get() != &(*items)[pick.index])) {
    return region;
  }
  picked.highlighted = pick.index;
  return ActivateMenuItem(picked, (*items)[pick.index], *view.config, fx);
}

MenuRegion ReduceMenu(const MenuRegion& region, const View& view,
                      const Input& input, Fx& fx) {
  if (const auto* panel = As<OpenPluginPanel>(input)) {
    return ShowPluginPanel(region, *view.next, *panel);
  }
  const auto* open = std::get_if<menu::Open>(&region);
  const std::vector<MenuNode>* items =
      open == nullptr ? nullptr : MenuItems(*view.next, *open);
  if (const auto* toggle = As<OpenMenu>(input)) {
    return ToggledMenu(region, open, view, items, *toggle);
  }
  if (open == nullptr) {
    return region;
  }
  if (const auto* back = As<MenuBack>(input)) {
    if (back->presented_page && &back->presented_page->children != items) {
      return region;
    }
    if (ShowsColumns(*view.config, *open) || OnFirstFlatPage(view, *open)) {
      return menu::Closed{};
    }
    return CloseOrPop(*open);
  }
  if (items == nullptr || open->highlighted >= items->size()) {
    return menu::Closed{};
  }
  if (const auto* navigate = As<MenuNavigate>(input)) {
    return NavigateMenu(*open, view, *items, navigate->direction);
  }
  if (As<MenuActivate>(input) != nullptr) {
    return ActivateMenuItem(*open, (*items)[open->highlighted], *view.config,
                            fx);
  }
  if (const auto* pick = As<MenuPick>(input)) {
    return PickMenuItem(region, *open, view, items, *pick, fx);
  }
  return region;
}

void ApplyAdRules(UiState& next) {
  if (InAdBreak(next)) {
    next.menu = menu::Closed{};
    next.scrub = scrub::Idle{};
  }
}

void ValidateMenu(UiState& next) {
  const auto* open = std::get_if<menu::Open>(&next.menu);
  if (open == nullptr) {
    return;
  }
  const std::vector<MenuNode>* items = MenuItems(next, *open);
  if (items == nullptr || open->highlighted >= items->size()) {
    next.menu = menu::Closed{};
  }
}

PresentationMode ModeOf(const PresentationRegion& region) {
  return Is<presentation::Fullscreen>(region) ? PresentationMode::kFullscreen
                                              : PresentationMode::kInline;
}

PresentationRegion RegionOf(PresentationMode mode) {
  return mode == PresentationMode::kFullscreen
             ? PresentationRegion{presentation::Fullscreen{}}
             : PresentationRegion{presentation::Inline{}};
}

PresentationRegion EnterPipMode(const View& view, Fx& fx) {
  const UiState& prev = *view.prev;
  presentation::PictureInPicture pip;
  pip.restore = ModeOf(prev.presentation);
  pip.captions_mirrored = view.config->pip_mirror_captions;
  if (const auto* open = std::get_if<menu::Open>(&prev.menu);
      open != nullptr && !open->plugin_root) {
    pip.menu = *open;
  }
  if (const auto* on = std::get_if<focus::On>(&prev.focus)) {
    pip.focus = on->target;
  }
  if (pip.captions_mirrored) {
    fx.Emit(SetCaptionMirroring{.enabled = true});
  }
  return pip;
}

PresentationRegion LeavePipMode(const presentation::PictureInPicture& pip,
                                PresentationMode reported, Fx& fx) {
  const PresentationMode target =
      reported == PresentationMode::kFullscreen ? reported : pip.restore;
  if (pip.captions_mirrored) {
    fx.Emit(SetCaptionMirroring{.enabled = false});
  }
  if (target != reported) {
    fx.Emit(RequestPresentation{.mode = target});
  }
  return RegionOf(target);
}

PresentationRegion ReducePresentationMode(const View& view, const Input& input,
                                          Fx& fx) {
  const PresentationRegion& region = view.prev->presentation;
  const auto* pip = std::get_if<presentation::PictureInPicture>(&region);
  if (const auto* changed = As<PresentationChanged>(input)) {
    if (changed->mode == PresentationMode::kPictureInPicture) {
      return pip != nullptr ? region : EnterPipMode(view, fx);
    }
    return pip != nullptr ? LeavePipMode(*pip, changed->mode, fx)
                          : RegionOf(changed->mode);
  }
  if (As<ToggleFullscreen>(input) != nullptr) {
    fx.Emit(RequestPresentation{.mode = Is<presentation::Fullscreen>(region)
                                            ? PresentationMode::kInline
                                            : PresentationMode::kFullscreen});
  }
  if (As<ExitPip>(input) != nullptr && pip != nullptr) {
    fx.Emit(RequestPresentation{.mode = pip->restore});
  }
  return region;
}

PipRequestRegion ReducePipRequest(const View& view, const Input& input,
                                  Fx& fx) {
  const UiState& prev = *view.prev;
  const UiState& next = *view.next;
  const auto* held = std::get_if<pip_request::Held>(&prev.pip_request);
  const bool automatic = As<AppBackgrounded>(input) != nullptr;
  const auto request = [&fx] {
    fx.Emit(RequestPresentation{.mode = PresentationMode::kPictureInPicture});
  };
  if (InPip(next) || !PlaybackAvailable(next) ||
      As<CancelPip>(input) != nullptr) {
    return pip_request::None{};
  }
  if (held != nullptr && !InAdBreak(next)) {
    request();
    return pip_request::None{};
  }
  if (As<EnterPip>(input) != nullptr || automatic) {
    if (!InAdBreak(next)) {
      request();
      return pip_request::None{};
    }
    return pip_request::Held{.automatic = automatic &&
                                          (held == nullptr || held->automatic)};
  }
  if (held != nullptr && As<AppForegrounded>(input) != nullptr &&
      held->automatic) {
    return pip_request::None{};
  }
  return prev.pip_request;
}

void ApplyPipRules(UiState& next, const UiState& prev) {
  if (InPip(next)) {
    next.menu = menu::Closed{};
    next.scrub = scrub::Idle{};
    return;
  }
  const auto* pip =
      std::get_if<presentation::PictureInPicture>(&prev.presentation);
  if (pip != nullptr && pip->menu) {
    next.menu = *pip->menu;
  }
}

chrome::Pinned PinsOf(const ChromeRegion& region) {
  const auto* pinned = std::get_if<chrome::Pinned>(&region);
  return pinned == nullptr ? chrome::Pinned{} : *pinned;
}

std::optional<ChromeRegion> ReduceAutoHideTimer(const ChromeRegion& region,
                                                const View& view,
                                                const TimerFired& timer,
                                                Fx& fx) {
  if (timer.kind != TimerKind::kAutoHide) {
    return std::nullopt;
  }
  const auto* hiding = std::get_if<chrome::AutoHiding>(&region);
  if (hiding == nullptr || hiding->timer != timer.generation) {
    return region;
  }
  if (view.now_us >= hiding->deadline_us) {
    return chrome::Hidden{};
  }
  fx.Emit(StartTimer{.kind = TimerKind::kAutoHide,
                     .generation = hiding->timer,
                     .delay_us = hiding->deadline_us - view.now_us});
  return region;
}

bool HoldsChrome(const StatisticsState& statistics) {
  return statistics.hold.has_value() && !statistics.hold->completed;
}

bool PinsChanged(const chrome::Pinned& pins, const chrome::Pinned& before,
                 const UiState& previous) {
  return pins.menu != MenuIsOpen(previous) || pins.pointer != before.pointer ||
         pins.scrub != Is<scrub::Scrubbing>(previous.scrub) ||
         pins.statistics != before.statistics;
}

ChromeRegion AutoHideChrome(const ChromeRegion& region, const View& view,
                            Fx& fx) {
  const UiState& next = *view.next;
  const std::int64_t hide_delay_ms = view.config->HideDelayMs(next.input);
  if (hide_delay_ms == 0) {
    return chrome::Shown{};
  }
  const bool pointer = !next.input || *next.input == InputKind::kPointer;
  const Micros delay =
      MillisToMicros(next.pointer_outside_player && pointer && !InAdBreak(next)
                         ? 500
                         : hide_delay_ms);
  const Micros deadline = view.now_us + delay;
  if (const auto* hiding = std::get_if<chrome::AutoHiding>(&region)) {
    if (deadline < hiding->deadline_us) {
      return chrome::AutoHiding{.deadline_us = deadline,
                                .timer = fx.Arm(TimerKind::kAutoHide, delay)};
    }
    return chrome::AutoHiding{.deadline_us = deadline, .timer = hiding->timer};
  }
  return chrome::AutoHiding{.deadline_us = deadline,
                            .timer = fx.Arm(TimerKind::kAutoHide, delay)};
}

ChromeRegion ReduceChrome(const ChromeRegion& region, const View& view,
                          const Input& input, Fx& fx) {
  if (InPip(*view.next)) {
    return chrome::Hidden{};
  }
  if (const auto* timer = As<TimerFired>(input)) {
    if (auto handled = ReduceAutoHideTimer(region, view, *timer, fx)) {
      return *handled;
    }
  }
  const UiState& prev = *view.prev;
  const UiState& next = *view.next;
  const chrome::Pinned before = PinsOf(region);
  chrome::Pinned pins{.menu = MenuIsOpen(next),
                      .pointer = before.pointer,
                      .scrub = Is<scrub::Scrubbing>(next.scrub),
                      .statistics = HoldsChrome(next.statistics)};
  if (As<PointerEntered>(input) != nullptr) {
    pins.pointer = true;
  } else if (As<PointerLeft>(input) != nullptr ||
             As<PointerLeftPlayer>(input) != nullptr) {
    pins.pointer = false;
  }
  const auto* steps = As<SeekSteps>(input);
  if ((As<HideControls>(input) != nullptr ||
       (steps != nullptr && steps->chrome_visible == false)) &&
      !pins.menu && !pins.scrub) {
    return chrome::Hidden{};
  }
  const bool activity = IsActivity(input) || InPip(prev);
  const bool pins_changed = PinsChanged(pins, before, prev);
  const bool playing = IsPlaying(next);
  const bool playing_changed = playing != IsPlaying(prev);
  if (view.config->layout == Layout::kTv && next.tv_start_pending && playing &&
      !Is<chrome::Hidden>(region) && !activity && !pins.menu && !pins.pointer &&
      !pins.scrub && !pins.statistics &&
      view.config->HideDelayMs(next.input) != 0) {
    return As<PlaybackStarted>(input) != nullptr
               ? ChromeRegion{chrome::WaitingForTvInput{}}
               : ChromeRegion{chrome::Shown{}};
  }
  if (Is<chrome::WaitingForTvInput>(region) && !activity && !pins_changed &&
      !next.media.paused && !next.tv_start_pending) {
    return region;
  }
  const bool outside_changed =
      next.pointer_outside_player != prev.pointer_outside_player;
  const bool ad_changed =
      next.pointer_outside_player && InAdBreak(next) != InAdBreak(prev);
  const bool input_changed =
      next.pointer_outside_player && next.input != prev.input;
  if (!activity && !pins_changed && !playing_changed && !outside_changed &&
      !Is<chrome::WaitingForTvInput>(region) && !ad_changed && !input_changed) {
    return region;
  }
  if (pins.menu || pins.pointer || pins.scrub || pins.statistics) {
    return pins;
  }
  if (!playing) {
    return chrome::Shown{};
  }
  if (Is<chrome::Hidden>(region) && !activity) {
    return region;
  }
  return AutoHideChrome(region, view, fx);
}

std::optional<ControlId> TabTarget(const std::vector<ControlView>& controls,
                                   std::optional<ControlId> from,
                                   bool backward) {
  std::vector<ControlId> order;
  for (const ControlView& control : controls) {
    if (control.focusable) {
      order.push_back(control.id);
    }
  }
  if (order.empty()) {
    return std::nullopt;
  }
  if (!from) {
    return backward ? order.back() : order.front();
  }
  const auto found = std::ranges::find(order, *from);
  const auto index = static_cast<std::size_t>(found - order.begin());
  if (found == order.end()) {
    return order.front();
  }
  const std::size_t count = order.size();
  return order[backward ? (index + count - 1) % count : (index + 1) % count];
}

std::optional<ControlId> EdgeTarget(const View& view, ControlId from,
                                    Direction direction) {
  for (const FocusEdges& edges :
       BuildFocusEdges(*view.controls, *view.next, *view.config)) {
    if (edges.id != from) {
      continue;
    }
    switch (direction) {
      case Direction::kUp:
        return edges.up;
      case Direction::kDown:
        return edges.down;
      case Direction::kLeft:
        return edges.left;
      case Direction::kRight:
        return edges.right;
    }
  }
  return std::nullopt;
}

std::optional<ControlId> Primary(const std::vector<ControlView>& controls) {
  const ControlView* play = FindControl(controls, ControlId::kPlayPause);
  if (play != nullptr && play->focusable) {
    return play->id;
  }
  return TabTarget(controls, std::nullopt, false);
}

bool Focusable(const std::vector<ControlView>& controls, ControlId id) {
  const ControlView* control = FindControl(controls, id);
  return control != nullptr && control->focusable;
}

std::optional<ControlId> FocusTargetFor(const View& view, const Input& input,
                                        std::optional<ControlId> target,
                                        ControlId restore) {
  const std::vector<ControlView>& controls = *view.controls;
  if (As<FocusChrome>(input) != nullptr) {
    if (Focusable(controls, ControlId::kUpNextPlay)) {
      return ControlId::kUpNextPlay;
    }
    return Focusable(controls, restore) ? std::optional<ControlId>(restore)
                                        : Primary(controls);
  }
  if (const auto* focus_control = As<FocusControl>(input)) {
    return Focusable(controls, focus_control->id)
               ? std::optional<ControlId>(focus_control->id)
               : target;
  }
  if (const auto* move = As<MoveFocus>(input)) {
    const auto edge =
        target ? EdgeTarget(view, *target, move->direction) : std::nullopt;
    return edge ? edge : target;
  }
  if (const auto* traverse = As<FocusTraverse>(input)) {
    return TabTarget(controls, target, traverse->backward);
  }
  if ((As<AdBreakStarted>(input) != nullptr ||
       As<AdSkipAvailable>(input) != nullptr) &&
      InAdBreak(*view.next) && target &&
      Focusable(controls, ControlId::kSkipAd)) {
    return ControlId::kSkipAd;
  }
  if (As<CancelUpNext>(input) != nullptr &&
      (target == ControlId::kUpNextPlay ||
       target == ControlId::kUpNextCancel)) {
    return Primary(controls);
  }
  if (target && !UpNextShown(*view.prev) && UpNextShown(*view.next) &&
      Focusable(controls, ControlId::kUpNextPlay)) {
    return ControlId::kUpNextPlay;
  }
  return target;
}

FocusRegion ReduceFocus(const FocusRegion& region, const View& view,
                        const Input* input) {
  const std::vector<ControlView>& controls = *view.controls;
  std::optional<ControlId> target;
  ControlId restore = ControlId::kPlayPause;
  if (const auto* none = std::get_if<focus::None>(&region)) {
    restore = none->restore;
  } else if (const auto* on = std::get_if<focus::On>(&region)) {
    target = on->target;
    restore = on->restore;
  }
  if (InAdBreak(*view.prev) && !InAdBreak(*view.next) &&
      view.prev->ad_focus_return) {
    restore = *view.prev->ad_focus_return;
    if (target) {
      target = restore;
    }
  }
  if (!ChromeVisible(*view.next)) {
    return focus::None{.restore = target.value_or(restore)};
  }
  if (const auto* pip =
          std::get_if<presentation::PictureInPicture>(&view.prev->presentation);
      pip != nullptr && pip->focus) {
    target = pip->focus;
  }
  if (input != nullptr) {
    target = FocusTargetFor(view, *input, target, restore);
  }
  if (target && !Focusable(controls, *target)) {
    target = *target == ControlId::kReplayCentre ||
                     *target == ControlId::kUpNextPlay ||
                     *target == ControlId::kUpNextCancel ||
                     (*target == ControlId::kMute && InAdBreak(*view.next))
                 ? Primary(controls)
                 : NearestFocusable(controls, *target);
  }
  if (!target) {
    return focus::None{.restore = restore};
  }
  return focus::On{.target = *target, .restore = *target};
}

std::optional<ControlId> FocusedControl(const FocusRegion& region) {
  const auto* on = std::get_if<focus::On>(&region);
  return on == nullptr ? std::nullopt : std::optional<ControlId>(on->target);
}

bool AdOnlyControl(ControlId id) {
  return id == ControlId::kSkipAd || id == ControlId::kAdLearnMore;
}

std::optional<ControlId> ReduceAdFocusReturn(const UiState& previous,
                                             const UiState& next,
                                             const Input& input) {
  if (!InAdBreak(next)) {
    return std::nullopt;
  }
  const std::optional<ControlId> before = FocusedControl(previous.focus);
  const std::optional<ControlId> after = FocusedControl(next.focus);
  if (!before || !after || before == after) {
    return previous.ad_focus_return;
  }
  const bool chosen = As<MoveFocus>(input) != nullptr ||
                      As<FocusTraverse>(input) != nullptr ||
                      As<FocusControl>(input) != nullptr;
  if (chosen && !AdOnlyControl(*after)) {
    return std::nullopt;
  }
  if (previous.ad_focus_return || AdOnlyControl(*before)) {
    return previous.ad_focus_return;
  }
  return before;
}

void SyncPlayhead(UiState& next, Micros now_us) {
  const double rate = EffectiveRate(next);
  if (rate == NominalPlayheadRate(next.media)) {
    return;
  }
  next.media.catch_up_nominal_rate.reset();
  next.media.playhead =
      Playhead{.position_us = ExtrapolatePlayhead(next.media, now_us),
               .rate = rate,
               .anchor_us = now_us};
}

void SampleValue(UiState& next, Micros now_us, Fx& fx) {
  if (!IsPlaying(next)) {
    next.media.value_timer = 0;
    next.media.value_position_us = ExtrapolatePlayhead(next.media, now_us);
  } else if (next.media.value_timer == 0) {
    next.media.value_timer =
        fx.Arm(TimerKind::kValueText, kValueTextIntervalUs);
  }
}

void Announce(UiState& next, std::string key, std::vector<TextArg> args,
              Politeness politeness) {
  next.announcements.push_back(
      Announcement{.sequence = next.next_announcement++,
                   .key = std::move(key),
                   .args = std::move(args),
                   .politeness = politeness});
}

void AnnounceCode(const UiState& prev, UiState& next) {
  if (!next.statistics.code || next.statistics.code->entered.empty()) {
    return;
  }
  const std::size_t entered = next.statistics.code->entered.size();
  if (prev.statistics.code && prev.statistics.code->entered.size() == entered) {
    return;
  }
  Announce(
      next, "statistics.progress",
      {TextArg{.name = "entered", .value = static_cast<std::int64_t>(entered)},
       TextArg{.name = "total",
               .value = static_cast<std::int64_t>(kStatisticsCode.size())}},
      Politeness::kPolite);
}

void AnnounceChanges(const UiState& prev, UiState& next) {
  if (prev.media.paused != next.media.paused && PlaybackAvailable(prev) &&
      PlaybackAvailable(next)) {
    Announce(next, next.media.paused ? "announce.pause" : "announce.play", {},
             Politeness::kPolite);
  }
  if (prev.media.seeking && !next.media.seeking) {
    Announce(next, "announce.seeked",
             {TextArg{.name = "position_s",
                      .value = next.media.playhead.position_us / 1'000'000}},
             Politeness::kPolite);
  }
  if (const auto* error = std::get_if<playback::Error>(&next.playback);
      error != nullptr && !Is<playback::Error>(prev.playback)) {
    Announce(next, "announce.error",
             {TextArg{.name = "code",
                      .value = static_cast<std::int64_t>(error->code)}},
             Politeness::kAssertive);
  }
  if (prev.media.live && next.media.live &&
      prev.media.at_live_edge != next.media.at_live_edge &&
      PlaybackAvailable(prev) && !Is<playback::Loading>(prev.playback) &&
      PlaybackAvailable(next)) {
    Announce(next,
             next.media.at_live_edge ? "announce.live_edge"
                                     : "announce.behind_live_edge",
             {}, Politeness::kPolite);
  }
  if (!InAdBreak(prev) && InAdBreak(next)) {
    Announce(next, "announce.ad_started", {}, Politeness::kPolite);
  }
  AnnounceCode(prev, next);
}

void ReducePresentationAvailability(UiState& next, const Input& input) {
  const auto* changed = As<PresentationAvailabilityChanged>(input);
  if (changed == nullptr) {
    return;
  }
  if (changed->mode == PresentationMode::kFullscreen) {
    next.fullscreen_available = changed->available;
  } else if (changed->mode == PresentationMode::kPictureInPicture) {
    next.pip_available = changed->available;
  }
}

void ReducePicture(UiState& next, const Input& input) {
  if (As<LoadStarted>(input) != nullptr ||
      As<SourceCleared>(input) != nullptr) {
    ClearPicture(next);
  } else if (As<AdBreakStarted>(input) != nullptr) {
    ExpireAdPicture(next);
  } else if (As<AdBreakEnded>(input) != nullptr) {
    ClearAdPicture(next);
  } else if (const auto* changed = As<PictureChanged>(input)) {
    LatchPicture(next, changed->geometry, changed->new_period);
  }
}

void ReduceAnimationState(UiState& next, const Input& input, Fx& fx) {
  if (const auto* environment = As<AnimationEnvironmentChanged>(input)) {
    next.environment =
        AnimationEnvironment{.low_memory = environment->low_memory,
                             .power_saving = environment->power_saving,
                             .thermal = environment->thermal,
                             .visible = environment->visible};
  } else if (const auto* motion = As<SystemMotionChanged>(input)) {
    next.system_reduced_motion = motion->reduced;
  } else if (As<FrameLate>(input) != nullptr) {
    next.late_frame_timer = fx.Arm(TimerKind::kLateFrame, kLateFrameHoldUs);
  } else if (const auto* timer = As<TimerFired>(input)) {
    if (timer->kind == TimerKind::kLateFrame &&
        timer->generation == next.late_frame_timer) {
      next.late_frame_timer = 0;
    }
  } else if (const auto* captions = As<CaptionsChanged>(input)) {
    next.captions = captions->showing;
    next.captions_available = captions->available || captions->showing;
  } else if (As<LoadStarted>(input) != nullptr ||
             As<SourceCleared>(input) != nullptr) {
    next.captions = false;
    next.captions_available = false;
  }
}

bool WarrantsNotice(const PlaybackWarned& warned) {
  switch (warned.code) {
    case base::ErrorCode::kLiveBehindWindow:
    case base::ErrorCode::kCapabilityChanged:
    case base::ErrorCode::kTextInvalid:
      return true;
    case base::ErrorCode::kMediaCorrupt:
      return warned.severity == base::ErrorSeverity::kDegraded;
    default:
      return false;
  }
}

void DropNotice(UiState& next) {
  next.notice.reset();
  next.notice_timer = 0;
}

void ShowNotice(UiState& next, const Notice& notice, Fx& fx) {
  next.notice = notice;
  next.notice_timer = fx.Arm(TimerKind::kNotice, kNoticeHoldUs);
}

bool ConnectionIsLost(const ConnectionLoss& loss) {
  return loss.attempt >= std::clamp(loss.attempt_limit, 1, kLostAfterAttempts);
}

void ShowConnectionNotice(UiState& next, NoticeKind kind, Fx& fx) {
  ShowNotice(
      next,
      Notice{.kind = kind, .code = {}, .sequence = ++next.connection_notices},
      fx);
}

void ReduceConnection(UiState& next, const ConnectionChanged& changed, Fx& fx) {
  if (Is<playback::Idle>(next.playback) || Is<playback::Error>(next.playback)) {
    return;
  }
  next.connection = changed.loss;
  if (!changed.loss) {
    if (next.connection_announced) {
      next.connection_announced = false;
      ShowConnectionNotice(next, NoticeKind::kConnectionRestored, fx);
    }
    return;
  }
  if (next.connection_announced || !ConnectionIsLost(*changed.loss)) {
    return;
  }
  next.connection_announced = true;
  if (Is<playback::Playing>(next.playback) ||
      Is<playback::Paused>(next.playback)) {
    ShowConnectionNotice(next, NoticeKind::kConnectionLost, fx);
  }
}

bool EndsNotice(const UiState& state, const Input& input) {
  if (As<DismissNotice>(input) != nullptr) {
    return true;
  }
  const auto* timer = As<TimerFired>(input);
  return timer != nullptr && timer->kind == TimerKind::kNotice &&
         timer->generation == state.notice_timer;
}

void ReduceWarning(UiState& next, const Input& input, Fx& fx) {
  if (As<LoadStarted>(input) != nullptr ||
      As<SourceCleared>(input) != nullptr ||
      As<PlaybackFailed>(input) != nullptr) {
    next.warning.reset();
    next.connection.reset();
    next.connection_announced = false;
    DropNotice(next);
  } else if (const auto* changed = As<ConnectionChanged>(input)) {
    ReduceConnection(next, *changed, fx);
  } else if (const auto* warned = As<PlaybackWarned>(input);
             warned != nullptr && !Is<playback::Idle>(next.playback) &&
             !Is<playback::Error>(next.playback)) {
    const bool repeated =
        next.warning && next.warning->sequence == warned->sequence;
    next.warning = *warned;
    if (!repeated && WarrantsNotice(*warned)) {
      ShowNotice(next,
                 Notice{.kind = NoticeKind::kWarning,
                        .code = warned->code,
                        .sequence = warned->sequence},
                 fx);
    }
  } else if (EndsNotice(next, input)) {
    DropNotice(next);
  }
}

void ReduceUpNext(UiState& next, const UiState& prev, const Input& input,
                  Fx& fx) {
  UpNext& up_next = next.up_next;
  if (const auto* report = As<ReportUpNext>(input)) {
    up_next.available = report->available;
  }
  const bool reloaded =
      As<LoadStarted>(input) != nullptr || As<SourceCleared>(input) != nullptr;
  if (reloaded || !UpNextShown(next)) {
    up_next.timer = 0;
    up_next.remaining_seconds = 0;
    if (reloaded || !Is<playback::Ended>(next.playback)) {
      up_next.cancelled = false;
    }
    return;
  }
  const auto* timer = As<TimerFired>(input);
  if (As<CancelUpNext>(input) != nullptr || As<PlayNext>(input) != nullptr) {
    up_next.cancelled = true;
    up_next.timer = 0;
    up_next.remaining_seconds = 0;
  } else if (!UpNextShown(prev) && !up_next.cancelled) {
    up_next.remaining_seconds = kUpNextCountdownSeconds;
    up_next.timer = fx.Arm(TimerKind::kUpNext, kUpNextStepUs);
  } else if (timer != nullptr && timer->kind == TimerKind::kUpNext &&
             timer->generation == up_next.timer) {
    if (!MenuIsOpen(next) && !Is<scrub::Scrubbing>(next.scrub)) {
      --up_next.remaining_seconds;
    }
    if (up_next.remaining_seconds > 0) {
      up_next.timer = fx.Arm(TimerKind::kUpNext, kUpNextStepUs);
    } else {
      up_next.cancelled = true;
      up_next.timer = 0;
      fx.Emit(PlayNextRequested{});
    }
  }
}

bool SkipFeedbackFits(const UiState& state, const UiConfig& config) {
  return config.skip_feedback != SkipFeedback::kIcon &&
         config.layout != Layout::kTv && !MenuIsOpen(state) &&
         !InAdBreak(state) && !Is<playback::Error>(state.playback);
}

void ReduceSkipFeedback(UiState& next, const UiState& prev,
                        const UiConfig& config, Micros now_us,
                        const Input& input, Fx& fx) {
  const auto* timer = As<TimerFired>(input);
  const bool expired = timer != nullptr && next.skip &&
                       timer->kind == TimerKind::kSkipFeedback &&
                       timer->generation == next.skip->timer;
  if (expired || As<LoadStarted>(input) != nullptr ||
      As<SourceCleared>(input) != nullptr || !SkipFeedbackFits(next, config)) {
    next.skip.reset();
    return;
  }
  const auto* steps = As<SeekSteps>(input);
  if (steps == nullptr || steps->steps == 0 || !CanSeek(prev)) {
    return;
  }
  const bool backwards = steps->steps < 0;
  if (next.skip && next.skip->backwards != backwards) {
    next.skip.reset();
  }
  const Micros moved = std::abs(next.media.playhead.position_us -
                                ExtrapolatePlayhead(prev.media, now_us));
  if (!next.skip && moved < kSkipSmallestMoveUs) {
    return;
  }
  const Micros total = (next.skip ? next.skip->moved_us : 0) + moved;
  next.skip =
      SkipRun{.backwards = backwards,
              .moved_us = total,
              .timer = fx.Arm(TimerKind::kSkipFeedback, kSkipFeedbackHoldUs)};
}

void EmitActionEffects(const UiState& next, const Input& input, Fx& fx) {
  if (As<PassBack>(input) != nullptr) {
    fx.Emit(BackToApp{});
  } else if (As<SkipAd>(input) != nullptr) {
    fx.Emit(SkipAdRequested{});
  } else if (As<OpenAdClickThrough>(input) != nullptr) {
    fx.Emit(AdClickThroughRequested{});
  } else if (As<PlayNext>(input) != nullptr) {
    fx.Emit(PlayNextRequested{});
  } else if (const auto* custom = As<ActivateCustom>(input)) {
    for (const CustomControl& control : next.custom) {
      if (control.id == custom->id) {
        fx.Emit(CustomAction{.name = control.name});
      }
    }
  }
}

}

UiState InitialState() {
  UiState state;
  state.playback = playback::Idle{};
  state.chrome = chrome::Shown{};
  state.menu = menu::Closed{};
  state.ad = ad::Content{};
  state.presentation = presentation::Inline{};
  state.scrub = scrub::Idle{};
  state.focus = focus::None{};
  return state;
}

FocusRegion ReconcileFocus(const UiState& state, const UiConfig& config) {
  const std::vector<ControlView> controls = DeriveControls(state, config);
  const View view{.prev = &state,
                  .next = &state,
                  .config = &config,
                  .controls = &controls,
                  .now_us = 0};
  return ReduceFocus(state.focus, view, nullptr);
}

Step Reduce(const UiState& previous, const UiConfig& config, Micros now_us,
            const Input& input) {
  Step step{.state = previous, .effects = {}};
  UiState& next = step.state;
  const std::vector<ControlView> before = DeriveControls(previous, config);
  View view{.prev = &previous,
            .next = &next,
            .config = &config,
            .controls = &before,
            .now_us = now_us};
  const std::optional<Input> normalized = Normalize(view, input);
  if (!normalized) {
    return step;
  }
  const Input& in = *normalized;
  Fx fx{.effects = {}, .next_timer = previous.next_timer};
  ReduceCatalog(next, in);
  ReduceTrackPointer(next, in);
  if (As<PointerLeftPlayer>(in) != nullptr) {
    next.pointer_outside_player = true;
  } else if (As<PointerEnteredPlayer>(in) != nullptr) {
    next.pointer_outside_player = false;
  }
  if (const auto* use = As<UseInput>(in)) {
    next.input = use->kind;
  }
  if (const auto* report = As<ReportAdVolume>(in)) {
    next.ad_volume_fits = report->fits;
  }
  ReduceTimeChoice(next, previous, config, in);
  next.media = ReduceMedia(previous.media, in, view, fx);
  next.playback = ReducePlayback(previous.playback, view, in, fx);
  next.ad = ReduceAd(previous.ad, in, view.now_us);
  ReducePicture(next, in);
  ReduceWarning(next, in, fx);
  ReducePresentationAvailability(next, in);
  if (const auto* placement = As<ReplayCentrePlacementChanged>(in)) {
    next.replay_centre_placed = placement->placed;
  }
  next.scrub = ReduceScrub(previous.scrub, view, in, fx);
  next.menu =
      ReduceMenu(FollowMenuItems(previous.menu, previous, next, *view.config),
                 view, in, fx);
  next.presentation = ReducePresentationMode(view, in, fx);
  next.pip_request = ReducePipRequest(view, in, fx);
  ApplyPipRules(next, previous);
  ApplyAdRules(next);
  ReduceStatistics(next, config, now_us, in,
                   [&fx](TimerKind kind, Micros delay_us) {
                     return fx.Arm(kind, delay_us);
                   });
  ValidateMenu(next);
  if (As<LoadStarted>(in) != nullptr || As<SourceCleared>(in) != nullptr) {
    next.tv_start_pending = true;
  }
  next.chrome = ReduceChrome(previous.chrome, view, in, fx);
  if (As<PlaybackStarted>(in) != nullptr || IsActivity(in)) {
    next.tv_start_pending = false;
  }
  ReduceUpNext(next, previous, in, fx);
  ReduceSkipFeedback(next, previous, config, now_us, in, fx);
  const std::vector<ControlView> after = DeriveControls(next, config);
  view.controls = &after;
  next.focus = ReduceFocus(previous.focus, view, &in);
  next.ad_focus_return = ReduceAdFocusReturn(previous, next, in);
  EmitActionEffects(next, in, fx);
  ReduceAnimationState(next, in, fx);
  StartAnimations(next, previous, config, now_us, in, before, after);
  SyncPlayhead(next, now_us);
  SampleValue(next, now_us, fx);
  AnnounceChanges(previous, next);
  if (HoldsPlayback(previous.scrub) != HoldsPlayback(next.scrub)) {
    fx.Emit(PlayerScrubHold{.held = HoldsPlayback(next.scrub)});
  }
  next.next_timer = fx.next_timer;
  step.effects = std::move(fx.effects);
  return step;
}

}
