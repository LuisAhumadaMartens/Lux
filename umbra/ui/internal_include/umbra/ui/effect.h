#ifndef UMBRA_UI_EFFECT_H_
#define UMBRA_UI_EFFECT_H_

#include <cstdint>
#include <string>
#include <variant>

#include "umbra/ui/types.h"

namespace umbra::ui {

struct PlayerPlay {};
struct PlayerPause {};
struct PlayerSeek {
  Micros position_us = 0;
  bool precise = true;
};
struct PlayerScrubHold {
  bool held = false;
};
struct PlayerSetVolume {
  double volume = 0;
};
struct PlayerSetMuted {
  bool muted = false;
};
struct PlayerToggleCaptions {};
struct PlayerSeekToLive {};
struct RequestPresentation {
  PresentationMode mode = PresentationMode::kInline;
};
struct StartTimer {
  TimerKind kind = TimerKind::kAutoHide;
  std::uint64_t generation = 0;
  Micros delay_us = 0;
};
struct BackToApp {};
struct CustomAction {
  std::string name;
};
struct MenuChoice {
  std::string item_id;
};
struct PluginChoice {
  std::string panel_id;
  std::string item_id;
};
struct SkipAdRequested {};
struct AdClickThroughRequested {};
struct AdPauseRequested {};
struct AdResumeRequested {};
struct PlayNextRequested {};
struct SetCaptionMirroring {
  bool enabled = false;
};

using Effect =
    std::variant<PlayerPlay, PlayerPause, PlayerSeek, PlayerSetVolume,
                 PlayerSetMuted, PlayerToggleCaptions, PlayerSeekToLive,
                 RequestPresentation, StartTimer, BackToApp, CustomAction,
                 MenuChoice, SkipAdRequested, SetCaptionMirroring,
                 AdClickThroughRequested, AdPauseRequested, AdResumeRequested,
                 PluginChoice, PlayerScrubHold, PlayNextRequested>;

struct SequencedEffect {
  std::uint64_t sequence = 0;
  Effect effect;
};

}

#endif
