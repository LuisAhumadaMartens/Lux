#ifndef LUX_DESKTOP_UI_THEME_ANIMATOR_H_
#define LUX_DESKTOP_UI_THEME_ANIMATOR_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/icons.h"
#include "lux/desktop_ui/vector_pose.h"
#include "umbra/theme/animation.h"
#include "umbra/theme/colour.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {

inline constexpr char kMenuOpenAnimation[] = "menu.open";
inline constexpr char kMenuCloseAnimation[] = "menu.close";
inline constexpr char kMenuPageAnimation[] = "menu.page";
inline constexpr char kMenuChoiceAnimation[] = "menu.choice";
inline constexpr std::string_view kBottomAnimationTarget = "region.bottom";

struct Pose {
  float opacity = 1;
  Point translate;
  float translate_y_px = 0;
  Point scale{1, 1};
  float rotate = 0;
  Point scale_origin{0.5F, 0.5F};
  Point rotate_origin{0.5F, 0.5F};
  std::optional<Rgba> colour;

  [[nodiscard]] bool Still() const;
  [[nodiscard]] Affine Over(const Rect& box) const;
};

struct DecorationMotion {
  std::shared_ptr<const umbra::theme::SvgIcon> shape;
  Pose pose;
};

struct IconMotion {
  Pose pose;
  std::vector<IconLayer> layers;
  std::vector<DecorationMotion> decorations;
};

struct SeekFeedback {
  IconId icon = IconId::kSeekForward;
  bool backwards = false;
  IconMotion motion;
};

struct ThemeSources {
  std::set<std::string> slots;
  std::map<std::string, umbra::theme::ResolvedAnimation> animations;
  IconSet icons;
  IconSet decorations;
  bool reduced_motion = false;
  umbra::theme::Palette palette = umbra::theme::Palette::kSrgb;
};

struct TrackValue {
  std::array<double, 2> numbers = {0, 0};
  Rgba colour;
  std::string_view from;
  std::string_view to;
  double mix = 0;
};

class ThemeAnimator {
 public:
  void SetTheme(std::shared_ptr<const ThemeSources> theme);
  void Update(const umbra::ui::ViewModel& view_model, std::int64_t now_us);

  [[nodiscard]] bool Animates(umbra::ui::AnimationSlot slot) const;
  [[nodiscard]] bool Playing(umbra::ui::AnimationSlot slot,
                             std::int64_t now_us) const;
  [[nodiscard]] bool Active(std::int64_t now_us) const;

  [[nodiscard]] Pose Items(std::size_t index, std::int64_t now_us) const;
  [[nodiscard]] Pose Region(std::string_view name, std::size_t index,
                            std::int64_t now_us, float bottom_height = 0) const;
  [[nodiscard]] std::optional<float> TvCaptionDrop(std::int64_t now_us) const;
  [[nodiscard]] Pose Knob(std::int64_t now_us) const;
  [[nodiscard]] Pose Track(std::int64_t now_us) const;
  [[nodiscard]] Pose Replay(std::int64_t now_us) const;

  [[nodiscard]] std::optional<IconMotion> Control(umbra::ui::ControlId id,
                                                  IconId icon,
                                                  std::int64_t now_us) const;
  [[nodiscard]] std::optional<IconMotion> Spinner(std::int64_t now_us) const;
  [[nodiscard]] std::optional<IconMotion> Error(std::int64_t now_us) const;
  [[nodiscard]] std::optional<SeekFeedback> Seek(std::int64_t now_us) const;

 private:
  struct Transition {
    const umbra::theme::ResolvedAnimation* animation = nullptr;
    std::int64_t start_us = 0;
    std::int64_t end_us = 0;
    bool tv = false;
    bool backwards = false;
    bool mirrored = false;
    std::string from;
    std::string to;
  };

  struct Loop {
    const umbra::theme::ResolvedAnimation* animation = nullptr;
    std::int64_t start_us = 0;
    bool still = false;
  };

  struct Playback {
    const umbra::theme::ResolvedAnimation* animation = nullptr;
    std::int64_t elapsed_us = 0;
    bool tv = false;
    bool backwards = false;
    bool mirrored = false;
    std::string_view from;
    std::string_view to;
  };

  [[nodiscard]] std::optional<Playback> At(umbra::ui::AnimationSlot slot,
                                           std::int64_t now_us) const;
  [[nodiscard]] Pose Target(umbra::ui::AnimationSlot slot,
                            std::string_view target, std::size_t index,
                            std::int64_t now_us, float bottom_height = 0) const;
  [[nodiscard]] IconMotion Icon(const Playback& playback,
                                std::string_view icon) const;
  [[nodiscard]] std::vector<DecorationMotion> Decorations(
      const Playback& playback) const;
  [[nodiscard]] TrackValue Value(
      const Playback& playback, const umbra::theme::ResolvedTrack& track) const;
  [[nodiscard]] TrackValue Shown(TrackValue value) const;
  [[nodiscard]] ShapeEdit Edit(const Playback& playback,
                               const umbra::theme::ResolvedTrack& track,
                               const TrackValue& value,
                               std::string_view part) const;
  [[nodiscard]] const umbra::theme::SvgIcon* Source(
      const Playback& playback, const std::string& name) const;

  std::shared_ptr<const ThemeSources> theme_;
  std::array<std::optional<Transition>, umbra::ui::kAnimationSlotCount>
      transitions_;
  std::optional<umbra::ui::AnimationSlot> loop_slot_;
  Loop loop_;
  std::optional<std::int64_t> replay_start_us_;
  std::uint64_t seen_ = 0;
};

[[nodiscard]] double TrackPosition(
    const umbra::theme::ResolvedAnimation& animation, std::int64_t stagger_ms,
    std::size_t index, std::int64_t elapsed_us, bool backwards);

[[nodiscard]] TrackValue SampleTrack(const umbra::theme::ResolvedTrack& track,
                                     double position);

}

#endif
