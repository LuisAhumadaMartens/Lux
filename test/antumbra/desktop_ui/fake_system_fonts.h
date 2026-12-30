#ifndef LUX_TEST_ANTUMBRA_DESKTOP_UI_FAKE_SYSTEM_FONTS_H_
#define LUX_TEST_ANTUMBRA_DESKTOP_UI_FAKE_SYSTEM_FONTS_H_

#include <fstream>
#include <ios>
#include <iterator>
#include <map>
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

  using GenericFonts =
      std::map<penumbra::GenericFontFamily, std::vector<penumbra::SystemFont>>;

  explicit FakeSystemFonts(std::vector<penumbra::SystemFont> fonts,
                           GenericFonts generics = {})
      : fonts_(std::move(fonts)), generics_(std::move(generics)) {}

  [[nodiscard]] std::vector<penumbra::SystemFont> FindFallbackFonts(
      char32_t code_point, std::string_view language) const override {
    requests_.push_back(
        {.code_point = code_point, .language = std::string(language)});
    return fonts_;
  }

  [[nodiscard]] std::vector<penumbra::SystemFont> FindGenericFonts(
      penumbra::GenericFontFamily family) const override {
    generic_requests_.push_back(family);
    const auto found = generics_.find(family);
    return found == generics_.end() ? std::vector<penumbra::SystemFont>{}
                                    : found->second;
  }

  [[nodiscard]] const std::vector<Request>& Requests() const {
    return requests_;
  }

  [[nodiscard]] const std::vector<penumbra::GenericFontFamily>&
  GenericRequests() const {
    return generic_requests_;
  }

 private:
  std::vector<penumbra::SystemFont> fonts_;
  GenericFonts generics_;
  mutable std::vector<Request> requests_;
  mutable std::vector<penumbra::GenericFontFamily> generic_requests_;
};

}

#endif
