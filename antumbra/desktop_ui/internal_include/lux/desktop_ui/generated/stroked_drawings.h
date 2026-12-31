#ifndef LUX_DESKTOP_UI_GENERATED_STROKED_DRAWINGS_H_
#define LUX_DESKTOP_UI_GENERATED_STROKED_DRAWINGS_H_

#include <string_view>

namespace lux::desktop_ui {

struct StrokedDrawing {
  std::string_view arc;
  std::string_view tip;
  std::string_view outline;
};

inline constexpr StrokedDrawing kSkipRingForward{
    .arc = R"(<path d="M17.5 6.7A8.6 8.6 0 1 1 12 4.7")",
    .tip = R"(<path d="M11.6 2.5v4.4l3.5-2.2z")",
    .outline = R"(<path d="M17.5 6.7A8.6 8.6 0 1 1 12 4.7M11.6 2.5v4.4l3.5-2.2z")"};
inline constexpr StrokedDrawing kSkipRingBack{
    .arc = R"(<path d="M6.5 6.7A8.6 8.6 0 1 0 12 4.7")",
    .tip = R"(<path d="M12.4 2.5v4.4l-3.5-2.2z")",
    .outline = R"(<path d="M6.5 6.7A8.6 8.6 0 1 0 12 4.7M12.4 2.5v4.4l-3.5-2.2z")"};

}

#endif
