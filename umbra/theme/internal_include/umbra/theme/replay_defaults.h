#ifndef UMBRA_THEME_REPLAY_DEFAULTS_H_
#define UMBRA_THEME_REPLAY_DEFAULTS_H_

#include <array>
#include <cstdint>

namespace umbra::theme {

struct ReplaySize {
  float below_width;
  float target;
  float icon;
  float centre_fraction;
};

inline constexpr std::array<ReplaySize, 4> kNarrowReplaySizes{{
    {240, 40, 40, 0.41F},
    {340, 46, 40, 0.41F},
    {480, 56, 40, 0.41F},
    {620, 56, 54, 0.5F},
}};
inline constexpr ReplaySize kDefaultReplaySize{
    .below_width = 0, .target = 72, .icon = 56, .centre_fraction = 0.5F};
inline constexpr std::array<float, 4> kReplayShade{4.0F / 255, 6.0F / 255,
                                                   16.0F / 255, 0.56F};
inline constexpr std::int64_t kReplayEntranceUs = 220'000;
inline constexpr float kReplayInitialScale = 0.7F;
inline constexpr std::array<double, 4> kReplayEasing{0.2, 0.9, 0.25, 1};

}

#endif
