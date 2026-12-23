#ifndef UMBRA_THEME_FONT_SANITISER_H_
#define UMBRA_THEME_FONT_SANITISER_H_

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>

namespace umbra::theme {

inline constexpr size_t kMaxFontUnpackedBytes = size_t{1} << 20;
inline constexpr size_t kMaxFontGlyphs = 2048;
inline constexpr std::string_view kFontSanitiserUnavailable =
    "font_sanitiser_unavailable";

enum class FontMode { kPack, kRuntime };

struct FontOutcome {
  bool ok = false;
  std::string bytes;
  std::string rule;
  std::string message;
};

class FontSanitiser {
 public:
  virtual ~FontSanitiser() = default;

  [[nodiscard]] virtual FontOutcome Sanitise(std::string_view stored,
                                             FontMode mode) const = 0;
};

[[nodiscard]] std::unique_ptr<FontSanitiser> CreateOpenTypeSanitiser();

}

#endif
