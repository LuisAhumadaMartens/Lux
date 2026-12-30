#ifndef PENUMBRA_INTERFACE_SYSTEM_FONTS_H_
#define PENUMBRA_INTERFACE_SYSTEM_FONTS_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "penumbra/interface/shared_bytes.h"

namespace penumbra {

struct SystemFont {
  SharedBytes data;
  std::uint32_t face_index = 0;
  std::string postscript_name;
};

enum class GenericFontFamily { kMonospace, kSerif, kSansSerif };

class SystemFontProvider {
 public:
  virtual ~SystemFontProvider() = default;
  [[nodiscard]] virtual std::vector<SystemFont> FindFallbackFonts(
      char32_t code_point, std::string_view language) const = 0;
  [[nodiscard]] virtual std::vector<SystemFont> FindGenericFonts(
      GenericFontFamily family) const {
    static_cast<void>(family);
    return {};
  }
};

}

#endif
