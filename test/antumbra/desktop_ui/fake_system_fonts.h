#ifndef LUX_TEST_ANTUMBRA_DESKTOP_UI_FAKE_SYSTEM_FONTS_H_
#define LUX_TEST_ANTUMBRA_DESKTOP_UI_FAKE_SYSTEM_FONTS_H_

#include <fstream>
#include <ios>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/system_fonts.h"

namespace lux::desktop_ui::testing {

inline penumbra::SystemFont FixtureSystemFont(const std::string& path,
                                              std::string postscript_name) {
  std::ifstream stream(path, std::ios::binary);
  return {.data = penumbra::SharedBytes::Adopt(
              {std::istreambuf_iterator<char>(stream),
               std::istreambuf_iterator<char>()}),
          .face_index = 0,
          .postscript_name = std::move(postscript_name)};
}

class FakeSystemFonts final : public penumbra::SystemFontProvider {
 public:
  struct Request {
    char32_t code_point;
    std::string language;
  };

  explicit FakeSystemFonts(std::vector<penumbra::SystemFont> fonts)
      : fonts_(std::move(fonts)) {}

  [[nodiscard]] std::vector<penumbra::SystemFont> FindFallbackFonts(
      char32_t code_point, std::string_view language) const override {
    requests_.push_back(
        {.code_point = code_point, .language = std::string(language)});
    return fonts_;
  }

  [[nodiscard]] const std::vector<Request>& Requests() const {
    return requests_;
  }

 private:
  std::vector<penumbra::SystemFont> fonts_;
  mutable std::vector<Request> requests_;
};

}

#endif
