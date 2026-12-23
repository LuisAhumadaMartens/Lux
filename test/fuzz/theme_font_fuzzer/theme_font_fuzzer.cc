#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string_view>

#include "umbra/theme/font_sanitiser.h"
#include "umbra/theme/font_sfnt.h"
#include "umbra/theme/font_spdx.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::string_view bytes(reinterpret_cast<const char*>(data), size);
  static_cast<void>(umbra::theme::IsSpdxExpression(bytes));
  static_cast<void>(umbra::theme::ReadFontDirectory(bytes));
  static_cast<void>(umbra::theme::SfntHasGlyphInstructions(bytes));
  static_cast<void>(umbra::theme::StripGlyphInstructions(bytes));
  static const std::unique_ptr<umbra::theme::FontSanitiser> sanitiser =
      umbra::theme::CreateOpenTypeSanitiser();
  const umbra::theme::FontOutcome runtime =
      sanitiser->Sanitise(bytes, umbra::theme::FontMode::kRuntime);
  if (runtime.ok) {
    const std::optional<std::uint16_t> glyphs =
        umbra::theme::SfntGlyphCount(runtime.bytes);
    if (!glyphs.has_value() || *glyphs > umbra::theme::kMaxFontGlyphs ||
        umbra::theme::SfntHasGlyphInstructions(runtime.bytes) !=
            std::optional<bool>(false)) {
      std::abort();
    }
  }
  const umbra::theme::FontOutcome pack =
      sanitiser->Sanitise(bytes, umbra::theme::FontMode::kPack);
  if (pack.ok && umbra::theme::SfntHasGlyphInstructions(pack.bytes) !=
                     std::optional<bool>(false)) {
    std::abort();
  }
  return 0;
}
