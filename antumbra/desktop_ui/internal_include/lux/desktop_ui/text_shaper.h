#ifndef LUX_DESKTOP_UI_TEXT_SHAPER_H_
#define LUX_DESKTOP_UI_TEXT_SHAPER_H_

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

#include "absl/functional/function_ref.h"
#include "absl/status/statusor.h"

namespace lux::desktop_ui {

inline constexpr std::size_t kSystemFaceId =
    std::numeric_limits<std::size_t>::max();

enum class TextDirection { kLeftToRight, kRightToLeft, kAuto, kTopToBottom };

struct ShapedGlyph {
  std::uint32_t glyph = 0;
  std::uint32_t cluster = 0;
  std::size_t face_id = 0;
  float x_offset = 0;
  float y_offset = 0;
  float x_advance = 0;
  float y_advance = 0;
};

struct ShapedText {
  std::vector<ShapedGlyph> glyphs;
  float advance = 0;
  TextDirection direction = TextDirection::kLeftToRight;
};

struct FontMetrics {
  float ascent = 0;
  float descent = 0;
  float line_gap = 0;
};

class SystemFallback;

struct TextShaperOptions {
  bool tabular_numbers = true;
};

class TextShaper {
 public:
  static absl::StatusOr<std::unique_ptr<TextShaper>> Create(
      std::span<const std::uint8_t> data, std::size_t index = 0,
      const TextShaperOptions& options = {});

  ~TextShaper();
  TextShaper(const TextShaper&) = delete;
  TextShaper& operator=(const TextShaper&) = delete;

  [[nodiscard]] ShapedText Shape(std::string_view utf8, TextDirection direction,
                                 std::string_view language = {}) const;
  [[nodiscard]] ShapedText ShapeWithoutFallback(std::string_view utf8,
                                                TextDirection direction) const;
  [[nodiscard]] bool HasGlyph(char32_t code_point) const;
  [[nodiscard]] ShapedText ShapeClock(std::string_view utf8) const;
  [[nodiscard]] FontMetrics Metrics() const;
  [[nodiscard]] float DigitCell() const;
  void SetFallback(std::shared_ptr<const TextShaper> fallback,
                   std::size_t face_id);
  void SetSystemFallback(std::shared_ptr<const SystemFallback> fallback);

 private:
  struct Handles;

  explicit TextShaper(std::unique_ptr<Handles> handles);

  std::unique_ptr<Handles> handles_;
  std::shared_ptr<const TextShaper> fallback_;
  std::size_t fallback_face_id_ = 0;
  std::shared_ptr<const SystemFallback> system_fallback_;
};

using ShapeMissingText =
    absl::FunctionRef<ShapedText(std::string_view, TextDirection)>;

[[nodiscard]] ShapedText ReplaceMissingGlyphs(const ShapedText& shaped,
                                              std::string_view text,
                                              ShapeMissingText fallback,
                                              std::size_t fallback_face_id);

}

#endif
