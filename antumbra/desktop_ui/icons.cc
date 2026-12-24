#include "lux/desktop_ui/icons.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "lux/desktop_ui/generated/icon_ids.h"
#include "lux/desktop_ui/structure.h"
#include "umbra/theme/default_icons.h"
#include "umbra/theme/raster.h"
#include "umbra/theme/svg_icon.h"

namespace lux::desktop_ui {

namespace {

struct NameEntry {
  IconId icon;
  std::string_view name;
};

constexpr auto kNames = std::to_array<NameEntry>({
#include "generated/icon_names.inc"
});

static_assert(kNames.size() == kIconCount);

}

IconId IconFromToken(std::string_view token) {
  struct Entry {
    std::string_view token;
    IconId icon;
  };
  static constexpr auto kEntries = std::to_array<Entry>({
#include "generated/icon_tokens.inc"
  });
  for (const Entry& entry : kEntries) {
    if (entry.token == token) {
      return entry.icon;
    }
  }
  return IconId::kDot;
}

std::string_view IconName(IconId icon) {
  for (const NameEntry& entry : kNames) {
    if (entry.icon == icon) {
      return entry.name;
    }
  }
  return {};
}

absl::StatusOr<std::shared_ptr<const IconSet>> DefaultIconSet() {
  auto icons = std::make_shared<IconSet>();
  for (const umbra::theme::DefaultIcon& source :
       umbra::theme::EmbeddedIcons()) {
    absl::StatusOr<umbra::theme::SvgIcon> parsed =
        umbra::theme::ReadSvgIcon(source.svg);
    if (!parsed.ok()) {
      return parsed.status();
    }
    icons->emplace(source.name, *std::move(parsed));
  }
  return icons;
}

int IconPixelsPerUnit(float density) {
  const float rounded = std::isfinite(density) ? std::ceil(density) : 1.0F;
  const int scale = static_cast<int>(
      std::clamp(rounded, 1.0F, static_cast<float>(kIconMaxDensity)));
  return kIconSupersample * scale;
}

IconCoverageAtlas::IconCoverageAtlas(int pixels_per_unit)
    : pixels_per_unit_(pixels_per_unit),
      glyph_(kIconGridUnits * pixels_per_unit),
      cell_(glyph_ + (2 * kIconCellPadding)),
      width_(kIconCellsPerRow * cell_),
      height_(static_cast<int>((kIconCount + kIconCellsPerRow - 1) /
                               kIconCellsPerRow) *
              cell_),
      pixels_(
          static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_),
          0) {}

absl::StatusOr<IconCoverageAtlas> IconCoverageAtlas::Create(
    const IconSet& icons, int pixels_per_unit) {
  if (pixels_per_unit <= 0 ||
      pixels_per_unit > umbra::theme::kMaxRasterDimension / kIconGridUnits) {
    return absl::InvalidArgumentError("icon atlas scale is out of range");
  }
  IconCoverageAtlas atlas(pixels_per_unit);
  for (const NameEntry& entry : kNames) {
    const auto found = icons.find(std::string(entry.name));
    if (found == icons.end()) {
      return absl::NotFoundError(
          absl::StrCat("theme has no icon ", entry.name));
    }
    if (absl::Status status = atlas.Redraw(entry.icon, found->second);
        !status.ok()) {
      return status;
    }
  }
  atlas.ClearDirty();
  return atlas;
}

IconAtlasRegion IconCoverageAtlas::CellRegion(IconId icon) const {
  const int index = static_cast<int>(icon);
  return IconAtlasRegion{.x = (index % kIconCellsPerRow) * cell_,
                         .y = (index / kIconCellsPerRow) * cell_,
                         .width = cell_,
                         .height = cell_};
}

IconAtlasCell IconCoverageAtlas::Cell(IconId icon) const {
  const IconAtlasRegion region = CellRegion(icon);
  const auto width = static_cast<float>(width_);
  const auto height = static_cast<float>(height_);
  return IconAtlasCell{
      .u0 = static_cast<float>(region.x) / width,
      .v0 = static_cast<float>(region.y) / height,
      .u1 = static_cast<float>(region.x + region.width) / width,
      .v1 = static_cast<float>(region.y + region.height) / height};
}

float IconCoverageAtlas::CellScale() const {
  return static_cast<float>(cell_) / static_cast<float>(glyph_);
}

absl::Status IconCoverageAtlas::Redraw(IconId icon,
                                       const umbra::theme::SvgIcon& source) {
  if (static_cast<std::size_t>(icon) >= kIconCount) {
    return absl::InvalidArgumentError("unknown icon");
  }
  absl::StatusOr<umbra::theme::CoverageBitmap> bitmap =
      umbra::theme::RasteriseIcon(source, glyph_, glyph_);
  if (!bitmap.ok()) {
    return bitmap.status();
  }
  const IconAtlasRegion region = CellRegion(icon);
  const auto stride = static_cast<std::size_t>(width_);
  const std::span<std::uint8_t> atlas(pixels_);
  const std::span<const std::uint8_t> glyph_pixels(bitmap->pixels);
  const auto glyph_size = static_cast<std::size_t>(glyph_);
  for (int row = 0; row < cell_; ++row) {
    const std::size_t offset =
        (static_cast<std::size_t>(region.y + row) * stride) +
        static_cast<std::size_t>(region.x);
    const std::span<std::uint8_t> line =
        atlas.subspan(offset, static_cast<std::size_t>(cell_));
    std::ranges::fill(line, std::uint8_t{0});
    const int glyph_row = row - kIconCellPadding;
    if (glyph_row < 0 || glyph_row >= glyph_) {
      continue;
    }
    const std::span<std::uint8_t> target =
        line.subspan(static_cast<std::size_t>(kIconCellPadding), glyph_size);
    std::ranges::copy(
        glyph_pixels.subspan(static_cast<std::size_t>(glyph_row) * glyph_size,
                             glyph_size),
        target.begin());
  }
  if (dirty_.has_value()) {
    const int left = std::min(dirty_->x, region.x);
    const int top = std::min(dirty_->y, region.y);
    const int right =
        std::max(dirty_->x + dirty_->width, region.x + region.width);
    const int bottom =
        std::max(dirty_->y + dirty_->height, region.y + region.height);
    dirty_ = IconAtlasRegion{
        .x = left, .y = top, .width = right - left, .height = bottom - top};
  } else {
    dirty_ = region;
  }
  return absl::OkStatus();
}

}
