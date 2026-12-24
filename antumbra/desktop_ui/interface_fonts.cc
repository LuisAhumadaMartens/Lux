#include "lux/desktop_ui/interface_fonts.h"

#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "lux/desktop_ui/embedded_font.h"
#include "lux/desktop_ui/font_face.h"
#include "lux/desktop_ui/text_shaper.h"

namespace lux::desktop_ui {

namespace {

struct Opened {
  std::shared_ptr<const FontFace> face;
  std::shared_ptr<TextShaper> shaper;
};

template <typename T>
std::shared_ptr<T> Keep(
    std::unique_ptr<T> object,
    const std::shared_ptr<const std::vector<std::uint8_t>>& data) {
  struct Holder {
    std::shared_ptr<const std::vector<std::uint8_t>> data;
    std::unique_ptr<T> object;
  };
  const auto holder = std::make_shared<Holder>(
      Holder{.data = data, .object = std::move(object)});
  return std::shared_ptr<T>(holder, holder->object.get());
}

absl::StatusOr<Opened> Open(
    std::span<const std::uint8_t> data,
    const std::shared_ptr<const std::vector<std::uint8_t>>& keep) {
  absl::StatusOr<std::unique_ptr<FontFace>> face = FontFace::Create(data);
  if (!face.ok()) {
    return face.status();
  }
  absl::StatusOr<std::unique_ptr<TextShaper>> shaper = TextShaper::Create(data);
  if (!shaper.ok()) {
    return shaper.status();
  }
  return Opened{.face = Keep(*std::move(face), keep),
                .shaper = Keep(*std::move(shaper), keep)};
}

}

absl::StatusOr<InterfaceFonts> BuildInterfaceFonts(
    const std::shared_ptr<const std::vector<std::uint8_t>>& inherited,
    const std::shared_ptr<const std::vector<std::uint8_t>>& system,
    std::shared_ptr<const SystemFallback> fallback) {
  InterfaceFonts fonts;
  absl::StatusOr<Opened> system_font =
      Open(system == nullptr ? EmbeddedFontData()
                             : std::span<const std::uint8_t>(*system),
           system);
  if (!system_font.ok()) {
    return system_font.status();
  }
  system_font->shaper->SetSystemFallback(std::move(fallback));
  fonts.system_face = system_font->face;
  if (inherited == nullptr) {
    fonts.face = system_font->face;
    fonts.shaper = system_font->shaper;
    return fonts;
  }
  absl::StatusOr<Opened> inherited_font = Open(*inherited, inherited);
  if (!inherited_font.ok()) {
    return inherited_font.status();
  }
  inherited_font->shaper->SetFallback(system_font->shaper, kSystemFaceId);
  fonts.face = inherited_font->face;
  fonts.shaper = inherited_font->shaper;
  return fonts;
}

}
