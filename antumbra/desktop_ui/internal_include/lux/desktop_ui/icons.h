#ifndef LUX_DESKTOP_UI_ICONS_H_
#define LUX_DESKTOP_UI_ICONS_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "lux/desktop_ui/generated/icon_ids.h"
#include "lux/desktop_ui/structure.h"
#include "umbra/theme/svg_icon.h"

namespace lux::desktop_ui {

using IconSet = std::map<std::string, umbra::theme::SvgIcon>;

[[nodiscard]] IconId IconFromToken(std::string_view token);

[[nodiscard]] std::string_view IconName(IconId icon);

[[nodiscard]] absl::StatusOr<std::shared_ptr<const IconSet>> DefaultIconSet();

[[nodiscard]] int IconPixelsPerUnit(float density);

struct IconAtlasCell {
  float u0 = 0;
  float v0 = 0;
  float u1 = 0;
  float v1 = 0;
};

struct IconAtlasRegion {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;

  friend bool operator==(const IconAtlasRegion&,
                         const IconAtlasRegion&) = default;
};

class IconCoverageAtlas {
 public:
  [[nodiscard]] static absl::StatusOr<IconCoverageAtlas> Create(
      const IconSet& icons, int pixels_per_unit);

  [[nodiscard]] int PixelsPerUnit() const { return pixels_per_unit_; }
  [[nodiscard]] int Width() const { return width_; }
  [[nodiscard]] int Height() const { return height_; }
  [[nodiscard]] int CellSize() const { return cell_; }
  [[nodiscard]] const std::vector<std::uint8_t>& Pixels() const {
    return pixels_;
  }
  [[nodiscard]] IconAtlasCell Cell(IconId icon) const;
  [[nodiscard]] IconAtlasRegion CellRegion(IconId icon) const;
  [[nodiscard]] float CellScale() const;

  absl::Status Redraw(IconId icon, const umbra::theme::SvgIcon& source);

  [[nodiscard]] const std::optional<IconAtlasRegion>& DirtyRegion() const {
    return dirty_;
  }
  void ClearDirty() { dirty_.reset(); }

 private:
  explicit IconCoverageAtlas(int pixels_per_unit);

  int pixels_per_unit_;
  int glyph_;
  int cell_;
  int width_;
  int height_;
  std::vector<std::uint8_t> pixels_;
  std::optional<IconAtlasRegion> dirty_;
};

}

#endif
