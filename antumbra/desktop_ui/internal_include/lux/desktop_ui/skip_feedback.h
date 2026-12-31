#ifndef LUX_DESKTOP_UI_SKIP_FEEDBACK_H_
#define LUX_DESKTOP_UI_SKIP_FEEDBACK_H_

#include <array>
#include <cstdint>
#include <memory>
#include <optional>

#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/skip_style.h"
#include "umbra/theme/svg_icon.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {

struct SkipFrame {
  bool backwards = false;
  std::int64_t seconds = 0;
  float arrival = 1;
  float alpha = 1;
  float beat = 0;
};

class SkipFeedbackMotion {
 public:
  void Follow(const std::optional<umbra::ui::SkipView>& skip,
              umbra::ui::SkipFeedback look, std::int64_t now_us);
  void Clear() { shown_.reset(); }

  [[nodiscard]] bool Active(std::int64_t now_us) const;
  [[nodiscard]] std::optional<SkipFrame> At(std::int64_t now_us,
                                            bool reduced_motion) const;

 private:
  std::optional<umbra::ui::SkipView> shown_;
  umbra::ui::SkipFeedback look_ = umbra::ui::SkipFeedback::kIcon;
  std::int64_t arrived_us_ = 0;
  std::int64_t beat_us_ = 0;
  std::int64_t left_us_ = 0;
  bool beating_ = false;
  bool leaving_ = false;
};

struct SkipSurroundings {
  Size viewport;
  bool backwards = false;
  bool upright = false;
  bool edge = false;
  bool disc = false;
  float play_size = 0;
  float play_centre = 0.5F;
  float control_height = 0;
  float clear_bottom = 0;
  bool statistics = false;
};

struct SkipSpot {
  Point centre;
  float size = 0;
};

[[nodiscard]] std::optional<SkipSpot> PlaceSkip(const SkipSurroundings& around);

[[nodiscard]] SkipStroke StrokeForBar(float bar_height);

struct SkipRing {
  std::shared_ptr<const umbra::theme::SvgIcon> halo;
  std::shared_ptr<const umbra::theme::SvgIcon> ring;
};

struct SkipShapes {
  std::array<std::array<SkipRing, 2>, kSkipStrokes.size()> rings;
  [[nodiscard]] const SkipRing& For(float bar_height, bool backwards) const;
};

[[nodiscard]] SkipShapes BuildSkipShapes();

}

#endif
