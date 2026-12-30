#ifndef LUX_DESKTOP_UI_ERROR_STYLE_H_
#define LUX_DESKTOP_UI_ERROR_STYLE_H_

#include "lux/desktop_ui/geometry.h"

namespace lux::desktop_ui {

struct ErrorMetrics {
  float padding;
  float gap;
  float title_size;
  float advice_size;
  float icon_size;
  float code_size;
  float code_margin;
  float retry_size;
  float retry_margin;
  float retry_padding_x;
  float retry_padding_y;
};

inline constexpr float kErrorCompactWidth = 480;
inline constexpr float kErrorContentWidth = 460;
inline constexpr float kErrorCopyInsetX = 14;
inline constexpr float kErrorCopyInsetY = 12;
inline constexpr float kErrorExitSize = 24;
inline constexpr float kErrorExitInsetX = 8;
inline constexpr float kErrorExitInsetY = 10;
inline constexpr float kErrorExitIconSize = 22;
inline constexpr float kErrorExitRight = 20;
inline constexpr float kErrorExitBottom = 14;
inline constexpr float kErrorAdviceColumns = 36;
inline constexpr float kErrorTitleLeading = 1.25F;
inline constexpr float kErrorAdviceOpacity = 0.8F;
inline constexpr float kErrorCodeOpacity = 0.62F;

inline constexpr Rgba kErrorText{1, 1, 1, 1};
inline constexpr Rgba kErrorRetryText{12 / 255.0F, 16 / 255.0F, 32 / 255.0F, 1};
inline constexpr Rgba kErrorScrim{5 / 255.0F, 7 / 255.0F, 16 / 255.0F, 0.78F};
inline constexpr Rgba kCompactErrorScrim{5 / 255.0F, 7 / 255.0F, 16 / 255.0F,
                                         0.84F};

[[nodiscard]] inline ErrorMetrics DefaultErrorMetrics(float width) {
  if (width < 240) {
    return {.padding = 10,
            .gap = 3,
            .title_size = 12,
            .advice_size = 12,
            .icon_size = 0,
            .code_size = 10,
            .code_margin = 1,
            .retry_size = 11,
            .retry_margin = 2,
            .retry_padding_x = 10,
            .retry_padding_y = 4};
  }
  if (width < 340) {
    return {.padding = 16,
            .gap = 5,
            .title_size = 14,
            .advice_size = 12,
            .icon_size = 0,
            .code_size = 11.5F,
            .code_margin = 1,
            .retry_size = 12.5F,
            .retry_margin = 5,
            .retry_padding_x = 11,
            .retry_padding_y = 5};
  }
  if (width < kErrorCompactWidth) {
    return {.padding = 16,
            .gap = 5,
            .title_size = 16,
            .advice_size = 12,
            .icon_size = 26,
            .code_size = 11.5F,
            .code_margin = 1,
            .retry_size = 12.5F,
            .retry_margin = 5,
            .retry_padding_x = 11,
            .retry_padding_y = 5};
  }
  return {.padding = 20,
          .gap = 8,
          .title_size = 18,
          .advice_size = 13,
          .icon_size = 44,
          .code_size = 11.5F,
          .code_margin = 4,
          .retry_size = 12.5F,
          .retry_margin = 8,
          .retry_padding_x = 11,
          .retry_padding_y = 5};
}

}

#endif
