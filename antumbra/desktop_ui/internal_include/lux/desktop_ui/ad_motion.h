#ifndef LUX_DESKTOP_UI_AD_MOTION_H_
#define LUX_DESKTOP_UI_AD_MOTION_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "lux/desktop_ui/icons.h"
#include "lux/desktop_ui/layout.h"
#include "umbra/theme/svg_icon.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {

struct AdSoundShape {
  std::shared_ptr<const umbra::theme::SvgIcon> speaker;
  std::shared_ptr<const umbra::theme::SvgIcon> waves;
  std::shared_ptr<const umbra::theme::SvgIcon> cross;
};

struct AdSoundShapes {
  std::optional<AdSoundShape> loud;
  std::optional<AdSoundShape> low;
};

[[nodiscard]] AdSoundShapes SplitSoundIcons(const IconSet& icons);

struct AdSoundPose {
  float cross = 0;
  float waves = 1;
  float waves_scale = 1;
  float icon = 1;
  float line = 0;
};

struct AdOpeningPose {
  float closed = 0;
  float slash = 0;
  float word = 1;
  float word_closed = 0;
  bool moves_time = true;
};

struct AdBarPose {
  std::optional<AdSoundPose> speaker;
  std::optional<AdOpeningPose> opening;
  float line = 1;
  float line_alpha = 1;
  float time_alpha = 1;
  float label_alpha = 1;
};

struct AdLabelParts {
  std::string head;
  std::string word;
  std::string slash;
  std::string tail;
};

[[nodiscard]] std::optional<AdLabelParts> SplitAdLabel(std::string_view full,
                                                       std::string_view brief);
[[nodiscard]] AdSoundPose AdSoundPoseAt(float elapsed_ms, bool reduced);
[[nodiscard]] AdOpeningPose AdOpeningPoseAt(float elapsed_ms);

class AdBarMotion {
 public:
  void Follow(const umbra::ui::ViewModel& view_model, const Layout& last,
              Size viewport, std::int64_t now_us);
  void Settle(const Layout& layout, std::int64_t now_us, bool reduced);

  [[nodiscard]] bool HoldsSpeaker() const { return sound_us_.has_value(); }
  [[nodiscard]] std::optional<int> HeldSteps() const;
  [[nodiscard]] AdBarPose PoseAt(std::int64_t now_us, bool reduced) const;
  [[nodiscard]] bool Active(std::int64_t now_us) const;

 private:
  struct Shown {
    bool line = false;
    bool time = false;
    bool label = false;
    bool shortened = false;
  };

  void Reset();

  std::string context_;
  std::optional<Shown> shown_;
  std::optional<std::int64_t> sound_us_;
  std::optional<std::int64_t> line_us_;
  std::optional<std::int64_t> time_us_;
  std::optional<std::int64_t> label_us_;
  std::optional<std::int64_t> opening_us_;
  bool speaker_shown_ = false;
  bool gave_way_ = false;
  bool refitted_early_ = false;
  bool opening_moves_time_ = true;
  int steps_ = 0;
};

}

#endif
