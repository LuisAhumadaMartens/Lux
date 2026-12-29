#include "lux/desktop_ui/interface_fonts.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <ranges>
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
    std::shared_ptr<const SystemFallback> fallback,
    const ThemeFontStack& stack) {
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
  fonts.face = system_font->face;
  fonts.shaper = system_font->shaper;
  std::optional<Opened> inherited_font;
  if (inherited != nullptr) {
    auto opened = Open(*inherited, inherited);
    if (!opened.ok()) {
      return opened.status();
    }
    inherited_font = *std::move(opened);
  }
  for (const auto& bytes : std::views::reverse(stack)) {
    std::optional<Opened> opened;
    if (bytes == nullptr) {
      opened = std::exchange(inherited_font, std::nullopt);
    } else if (auto bundled = Open(*bytes, bytes); bundled.ok()) {
      opened = *std::move(bundled);
    }
    if (!opened) {
      continue;
    }
    std::size_t id = kSystemFaceId;
    if (fonts.face != fonts.system_face) {
      fonts.intermediate_faces.push_back(fonts.face);
      id -= fonts.intermediate_faces.size();
    }
    opened->shaper->SetFallback(fonts.shaper, id);
    fonts.face = std::move(opened->face);
    fonts.shaper = std::move(opened->shaper);
  }
  return fonts;
}

}
