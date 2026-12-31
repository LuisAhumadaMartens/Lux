#ifndef LUX_DESKTOP_UI_ERROR_DETAILS_LAYOUT_H_
#define LUX_DESKTOP_UI_ERROR_DETAILS_LAYOUT_H_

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

}

#endif
