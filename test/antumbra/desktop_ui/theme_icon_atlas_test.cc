#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "gtest/gtest.h"
#include "lux/desktop_ui/generated/icon_ids.h"
#include "lux/desktop_ui/icons.h"
#include "lux/desktop_ui/structure.h"

namespace lux::desktop_ui {
namespace {

std::uint8_t CoverageAt(const IconCoverageAtlas& atlas, IconId icon,
                        double unit_x, double unit_y) {
  const IconAtlasRegion region = atlas.CellRegion(icon);
  const int scale = atlas.PixelsPerUnit();
  const int x = region.x + kIconCellPadding + static_cast<int>(unit_x * scale);
  const int y = region.y + kIconCellPadding + static_cast<int>(unit_y * scale);
  return atlas.Pixels()[(static_cast<std::size_t>(y) *
                         static_cast<std::size_t>(atlas.Width())) +
                        static_cast<std::size_t>(x)];
}

TEST(ThemeIconAtlasTest, TheFilledCaptionsGlyphHasTransparentTextCutouts) {
  const auto defaults = DefaultIconSet();
  ASSERT_TRUE(defaults.ok()) << defaults.status();
  const auto atlas = IconCoverageAtlas::Create(**defaults, 4);
  ASSERT_TRUE(atlas.ok()) << atlas.status();
  const IconId icon = IconFromToken("icon.captions_on");
  EXPECT_EQ(icon, IconId::kCaptionsOn);
  EXPECT_EQ(CoverageAt(*atlas, icon, 8, 7), 255);
  EXPECT_EQ(CoverageAt(*atlas, icon, 8, 10.5), 0);
  EXPECT_EQ(CoverageAt(*atlas, icon, 8, 14.75), 0);
}

TEST(ThemeIconAtlasTest, FillsMissingContractTwoIconsInOldCompiledThemes) {
  const auto defaults = DefaultIconSet();
  ASSERT_TRUE(defaults.ok()) << defaults.status();
  IconSet baseline = **defaults;
  for (const std::string_view name :
       {"arrow_down", "arrow_left", "arrow_right", "arrow_up", "back",
        "captions_on", "check", "chevron", "close", "copy", "stats"}) {
    ASSERT_EQ(baseline.erase(std::string(name)), 1U);
  }
  const auto atlas = IconCoverageAtlas::Create(baseline, 2);
  ASSERT_TRUE(atlas.ok()) << atlas.status();
  EXPECT_EQ(CoverageAt(*atlas, IconId::kStats, 7.5, 17), 255);
  EXPECT_EQ(CoverageAt(*atlas, IconId::kArrowUp, 12, 10), 255);
}

}
}
