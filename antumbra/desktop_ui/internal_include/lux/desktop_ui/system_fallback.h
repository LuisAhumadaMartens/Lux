#ifndef LUX_DESKTOP_UI_SYSTEM_FALLBACK_H_
#define LUX_DESKTOP_UI_SYSTEM_FALLBACK_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "lux/desktop_ui/font_face.h"
#include "lux/desktop_ui/text_shaper.h"
#include "penumbra/interface/system_fonts.h"

namespace lux::desktop_ui {

inline constexpr std::size_t kFirstFallbackFaceId = std::size_t{1} << 16;

struct FallbackCharacter {
  char32_t code_point = 0;
  std::size_t offset = 0;
};

[[nodiscard]] std::string_view ScriptLanguageOf(std::string_view utf8);

[[nodiscard]] std::optional<penumbra::GenericFontFamily> CssGenericFamily(
    std::string_view list);

class SystemFallback {
 public:
  explicit SystemFallback(
      std::shared_ptr<const penumbra::SystemFontProvider> provider);
  ~SystemFallback();
  SystemFallback(const SystemFallback&) = delete;
  SystemFallback& operator=(const SystemFallback&) = delete;

  [[nodiscard]] ShapedText Shape(std::string_view utf8, TextDirection direction,
                                 std::string_view language,
                                 const TextShaper& missing) const;
  [[nodiscard]] std::optional<ShapedText> ShapeGeneric(
      penumbra::GenericFontFamily family, std::string_view utf8,
      TextDirection direction, std::string_view language,
      const TextShaper& missing) const;
  [[nodiscard]] const FontFace* Find(std::size_t face_id) const;

 private:
  struct Face;
  struct Segment {
    std::size_t begin;
    const Face* face;
  };
  using FaceKey = std::tuple<const std::uint8_t*, std::uint32_t, std::string>;

  [[nodiscard]] const Face* GenericFace(
      penumbra::GenericFontFamily family) const;
  [[nodiscard]] const Face* FaceFor(char32_t code_point,
                                    const std::string& language) const;
  [[nodiscard]] const Face* Open(const penumbra::SystemFont& font) const;
  [[nodiscard]] std::vector<Segment> Split(
      std::span<const FallbackCharacter> characters,
      const std::string& language) const;

  std::shared_ptr<const penumbra::SystemFontProvider> provider_;
  mutable std::vector<std::unique_ptr<Face>> faces_;
  mutable std::map<FaceKey, const Face*> opened_;
  mutable std::map<std::string, std::vector<const Face*>> selected_;
  mutable std::map<std::pair<char32_t, std::string>, const Face*> matches_;
  mutable std::map<penumbra::GenericFontFamily, const Face*> generics_;
  mutable std::size_t queries_ = 0;
};

}

#endif
