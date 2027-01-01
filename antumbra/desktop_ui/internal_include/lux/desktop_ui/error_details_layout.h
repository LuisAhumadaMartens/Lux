#ifndef LUX_DESKTOP_UI_ERROR_DETAILS_LAYOUT_H_
#define LUX_DESKTOP_UI_ERROR_DETAILS_LAYOUT_H_

#include <cstdint>
#include <optional>

#include "lux/desktop_ui/error_style.h"
#include "lux/desktop_ui/layout.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {

struct ErrorDetailsInput {
  const LayoutInput* layout = nullptr;
  const umbra::ui::ErrorDetails* details = nullptr;
  ErrorMetrics size{};
  CardStyle style = CardStyle::kPanel;
  bool portrait = false;
  bool plain_retry = false;
  float side = 0;
  float max_width = 0;
};

void ArrangeErrorDetails(ErrorLayout& error, const ErrorDetailsInput& input);

struct ErrorSummaryOffsets {
  Point icon;
  Point title;
  Point advice;
  Point actions;
  Point code;
};

struct ErrorDetailsPose {
  std::optional<Rect> sheet;
  Point body;
  float body_alpha = 1;
  Point rows;
  float rows_alpha = 1;
  ErrorSummaryOffsets summary;
};

class ErrorDetailsMotion {
 public:
  void Follow(const std::optional<ErrorLayout>& previous,
              const std::optional<ErrorLayout>& next, Size viewport,
              std::int64_t now_us, bool reduced_motion);
  [[nodiscard]] ErrorDetailsPose At(const ErrorLayout& error,
                                    std::int64_t now_us) const;
  [[nodiscard]] bool Active(std::int64_t now_us) const;

 private:
  std::optional<std::int64_t> start_us_;
  Size viewport_;
  ErrorDetailsPose from_;
};
}

#endif
