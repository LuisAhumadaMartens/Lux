#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_touch.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "committed_theme.h"
#include "driver_harness.h"
#include "fake_system_fonts.h"
#include "harness.h"
#include "lux/design_tokens/design_tokens.h"
#include "lux/desktop_ui/accessibility_tree.h"
#include "lux/desktop_ui/ad_bar.h"
#include "lux/desktop_ui/ad_motion.h"
#include "lux/desktop_ui/animation.h"
#include "lux/desktop_ui/caption_fonts.h"
#include "lux/desktop_ui/caption_look.h"
#include "lux/desktop_ui/caption_motion.h"
#include "lux/desktop_ui/compose.h"
#include "lux/desktop_ui/cursor_visibility.h"
#include "lux/desktop_ui/desktop_theme.h"
#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/embedded_font.h"
#include "lux/desktop_ui/error_details_layout.h"
#include "lux/desktop_ui/font_face.h"
#include "lux/desktop_ui/generated/icon_ids.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/glyph_atlas.h"
#include "lux/desktop_ui/icons.h"
#include "lux/desktop_ui/input_translator.h"
#include "lux/desktop_ui/interface_fonts.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/line_pointing.h"
#include "lux/desktop_ui/menu_list.h"
#include "lux/desktop_ui/menu_motion.h"
#include "lux/desktop_ui/motion.h"
#include "lux/desktop_ui/notice_style.h"
#include "lux/desktop_ui/overlay_builder.h"
#include "lux/desktop_ui/seek_preview.h"
#include "lux/desktop_ui/skip_feedback.h"
#include "lux/desktop_ui/statistics.h"
#include "lux/desktop_ui/strings.h"
#include "lux/desktop_ui/structure.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/system_fallback.h"
#include "lux/desktop_ui/text_shaper.h"
#include "lux/desktop_ui/text_wrap.h"
#include "lux/desktop_ui/theme_animator.h"
#include "lux/desktop_ui/volume_slider.h"
#include "manifest_test_support.h"
#include "penumbra/desktop/video/overlay_frame.h"
#include "penumbra/desktop/video/video_geometry.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/system_fonts.h"
#include "scenarios.h"
#include "theme_fixture.h"
#include "umbra/observability/category.h"
#include "umbra/observability/log.h"
#include "umbra/observability/trace.h"
#include "umbra/player/ass_parser.h"
#include "umbra/player/text_track.h"
#include "umbra/player/webvtt_parser.h"
#include "umbra/settings/platform.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"
#include "umbra/text/caption_preferences.h"
#include "umbra/text/ttml_parser.h"
#include "umbra/theme/animation.h"
#include "umbra/theme/bundle.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/layout.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/runtime_loader.h"
#include "umbra/theme/svg_icon.h"
#include "umbra/ui/effect.h"
#include "umbra/ui/input.h"
#include "umbra/ui/keyboard_map.h"
#include "umbra/ui/player_menu.h"
#include "umbra/ui/state.h"
#include "umbra/ui/statistics.h"
#include "umbra/ui/types.h"
#include "umbra/ui/ui_player.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

const TextShaper& Shaper() {
  static const std::unique_ptr<TextShaper> shaper =
      *TextShaper::Create(EmbeddedFontData());
  return *shaper;
}

float Advance(const std::string& text) {
  return Shaper().Shape(text, TextDirection::kLeftToRight).advance;
}

template <typename T>
bool Contains(const std::vector<umbra::ui::Input>& inputs) {
  return std::ranges::any_of(inputs, [](const umbra::ui::Input& input) {
    const auto* intent = std::get_if<umbra::ui::Intent>(&input);
    return intent != nullptr && std::holds_alternative<T>(*intent);
  });
}

std::vector<umbra::ui::Input> Release(InputTranslator& translator,
                                      SDL_Event& event, const Layout& layout,
                                      bool chrome_visible,
                                      std::span<const std::string> devices) {
  event.type = SDL_EVENT_MOUSE_BUTTON_UP;
  auto inputs =
      translator.Translate(event, layout, chrome_visible, false, devices);
  if (event.button.which == SDL_TOUCH_MOUSEID) {
    EXPECT_TRUE(inputs.empty());
    SDL_Event released{};
    released.type = SDL_EVENT_FINGER_UP;
    released.tfinger.x = event.button.x / layout.viewport.width;
    released.tfinger.y = event.button.y / layout.viewport.height;
    inputs =
        translator.Translate(released, layout, chrome_visible, false, devices);
  }
  return inputs;
}

TEST(TextShapingTest, ShapesLatinTextIntoOneGlyphPerLetter) {
  const ShapedText shaped = Shaper().Shape("Play", TextDirection::kLeftToRight);
  EXPECT_EQ(shaped.glyphs.size(), 4U);
  EXPECT_GT(shaped.advance, 0.0F);
  for (std::size_t index = 0; index < shaped.glyphs.size(); ++index) {
    EXPECT_EQ(shaped.glyphs.at(index).cluster, index);
    EXPECT_NE(shaped.glyphs.at(index).glyph, 0U);
  }
}

TEST(TextShapingTest, AppliesKerningFromTheFont) {
  const float pair = Advance("AV");
  const float separate = Advance("A") + Advance("V");
  EXPECT_LT(pair, separate);
}

TEST(TextShapingTest, TabularNumbersKeepDigitsTheSameWidth) {
  EXPECT_FLOAT_EQ(Advance("1"), Advance("0"));
  EXPECT_FLOAT_EQ(Advance("1:11"), Advance("0:00"));
}

TEST(TextShapingTest, RightToLeftDirectionReversesTheVisualOrder) {
  const ShapedText ltr = Shaper().Shape("abc", TextDirection::kLeftToRight);
  const ShapedText rtl = Shaper().Shape("abc", TextDirection::kRightToLeft);
  ASSERT_EQ(rtl.glyphs.size(), 3U);
  EXPECT_EQ(ltr.glyphs.front().cluster, 0U);
  EXPECT_EQ(rtl.glyphs.front().cluster, 2U);
  EXPECT_EQ(rtl.glyphs.front().glyph, ltr.glyphs.back().glyph);
  EXPECT_NEAR(rtl.advance, ltr.advance, 0.05F);
}

TEST(TextShapingTest, TopToBottomDirectionAdvancesAlongTheColumn) {
  const ShapedText shaped = Shaper().Shape("abc", TextDirection::kTopToBottom);
  ASSERT_EQ(shaped.glyphs.size(), 3U);
  EXPECT_EQ(shaped.direction, TextDirection::kTopToBottom);
  float total = 0;
  for (const ShapedGlyph& glyph : shaped.glyphs) {
    EXPECT_FLOAT_EQ(glyph.x_advance, 0.0F);
    EXPECT_GT(glyph.y_advance, 0.0F);
    EXPECT_LT(glyph.x_offset, 0.0F);
    total += glyph.y_advance;
  }
  EXPECT_FLOAT_EQ(shaped.advance, total);
}

TEST(TextShapingTest, HorizontalDirectionsLeaveTheColumnAdvanceAtZero) {
  for (const TextDirection direction :
       {TextDirection::kLeftToRight, TextDirection::kRightToLeft}) {
    for (const ShapedGlyph& glyph : Shaper().Shape("abc", direction).glyphs) {
      EXPECT_FLOAT_EQ(glyph.y_advance, 0.0F);
    }
  }
}

TEST(TextShapingTest, EmptyTextShapesToNothing) {
  const ShapedText shaped = Shaper().Shape("", TextDirection::kLeftToRight);
  EXPECT_TRUE(shaped.glyphs.empty());
  EXPECT_FLOAT_EQ(shaped.advance, 0.0F);
}

TEST(TextShapingTest, KeepsEveryGlyphInALongAsciiRun) {
  const std::string text(4096, 'A');
  const auto shaped = Shaper().Shape(text, TextDirection::kAuto);
  EXPECT_EQ(shaped.direction, TextDirection::kLeftToRight);
  EXPECT_EQ(shaped.glyphs.size(), text.size());
}

TEST(TextShapingTest, MetricsDescribeAnEmBox) {
  const FontMetrics metrics = Shaper().Metrics();
  EXPECT_GT(metrics.ascent, 0.5F);
  EXPECT_GT(metrics.descent, 0.0F);
  EXPECT_LT(metrics.ascent + metrics.descent, 1.6F);
}

CaptionFontAttachments InterAttachment() {
  return std::make_shared<const std::vector<penumbra::SharedBytes>>(
      std::vector{penumbra::SharedBytes::Copy(EmbeddedFontData())});
}

TEST(CaptionFontsTest, MatchesFamilyAndUsesBundledGlyphsForMissingClusters) {
  const CaptionFonts fonts(InterAttachment());
  const auto* face = fonts.Match("iNtEr", false, false);
  ASSERT_NE(face, nullptr);
  EXPECT_EQ(fonts.Find(face->id), face);
  for (const auto direction :
       {TextDirection::kLeftToRight, TextDirection::kRightToLeft}) {
    const auto shaped = face->Shape("A\U000F0000B", direction, Shaper());
    ASSERT_EQ(shaped.glyphs.size(), 3U);
    EXPECT_EQ(shaped.glyphs.front().face_id, face->id);
    EXPECT_EQ(shaped.glyphs.at(1).face_id, 0U);
    EXPECT_EQ(shaped.glyphs.at(1).cluster, 1U);
    EXPECT_EQ(shaped.glyphs.back().face_id, face->id);
  }
}

TEST(CaptionFontsTest, SkipsAnIncompleteFontAndUsesTheNextAttachment) {
  const auto attachments =
      std::make_shared<const std::vector<penumbra::SharedBytes>>(
          std::vector{penumbra::SharedBytes::Copy(EmbeddedFontData().first(4)),
                      penumbra::SharedBytes::Copy(EmbeddedFontData())});
  const CaptionFonts fonts(attachments);
  EXPECT_NE(fonts.Match("Inter", false, false), nullptr);
  EXPECT_EQ(fonts.Find(2), nullptr);
}

TEST(CaptionFontsTest, InvalidCollectionDirectoriesLeaveTheNextFontItsBudget) {
  const std::vector<std::uint8_t> header{'t', 't', 'c', 'f', 0, 1,
                                         0,   0,   0,   0,   0, 64};
  auto oversized = header;
  oversized.back() = 65;
  oversized.resize(header.size() + (65 * sizeof(std::uint32_t)));
  auto missing_signature_fields = header;
  missing_signature_fields.at(5) = 2;
  missing_signature_fields.resize(header.size() + (64 * sizeof(std::uint32_t)));
  for (const auto& directory : {header, oversized, missing_signature_fields}) {
    const auto attachments =
        std::make_shared<const std::vector<penumbra::SharedBytes>>(
            std::vector{penumbra::SharedBytes::Copy(directory),
                        penumbra::SharedBytes::Copy(EmbeddedFontData())});
    const CaptionFonts fonts(attachments);
    ASSERT_NE(fonts.Match("Inter", false, false), nullptr);
    EXPECT_EQ(fonts.Find(2), nullptr);
  }
}

TEST(CaptionFontsTest, ShapesLongRunsWithTheBundledFace) {
  const CaptionFonts fonts(InterAttachment());
  const auto* face = fonts.Match("Inter", false, false);
  ASSERT_NE(face, nullptr);
  std::string text(4096, 'A');
  const auto attached = face->Shape(text, TextDirection::kAuto, Shaper());
  ASSERT_EQ(attached.glyphs.size(), text.size());
  EXPECT_EQ(attached.glyphs.back().face_id, face->id);
  text += 'A';
  const auto bundled = face->Shape(text, TextDirection::kRightToLeft, Shaper());
  EXPECT_EQ(bundled.direction, TextDirection::kRightToLeft);
  ASSERT_EQ(bundled.glyphs.size(), text.size());
  EXPECT_EQ(bundled.glyphs.front().cluster, text.size() - 1);
  EXPECT_TRUE(std::ranges::all_of(bundled.glyphs, [](const ShapedGlyph& glyph) {
    return glyph.face_id == 0;
  }));
}

TEST(CaptionFontsTest, UnavailableFamiliesReportFallbackOncePerCollection) {
  class CapturingSink final : public umbra::observability::Sink {
   public:
    void Write(const umbra::observability::LogRecord& record) override {
      if (record.message ==
          "ASS caption font unavailable; using the bundled fallback") {
        ++warnings;
      }
    }
    int warnings = 0;
  };
  const auto sink = std::make_shared<CapturingSink>();
  umbra::observability::SetSink(sink);
  for (int playback = 0; playback < 2; ++playback) {
    const CaptionFonts fonts(nullptr);
    EXPECT_EQ(fonts.Match("Missing", false, false), nullptr);
    EXPECT_EQ(fonts.Match("Missing", false, false), nullptr);
  }
  umbra::observability::SetSink(nullptr);
  EXPECT_EQ(sink->warnings, 2);
}

TEST(GlyphAtlasTest, RasterisesOnceAndReusesTheEntry) {
  const std::unique_ptr<FontFace> face = *FontFace::Create(EmbeddedFontData());
  GlyphAtlas atlas(256);
  const ShapedText shaped = Shaper().Shape("H", TextDirection::kLeftToRight);
  const auto first = atlas.Lookup(*face, shaped.glyphs.front().glyph, 16.0F);
  ASSERT_TRUE(first.ok());
  EXPECT_GT(first->width, 0);
  EXPECT_TRUE(atlas.Dirty());
  atlas.ClearDirty();
  const auto second = atlas.Lookup(*face, shaped.glyphs.front().glyph, 16.0F);
  ASSERT_TRUE(second.ok());
  EXPECT_EQ(first->u0, second->u0);
  EXPECT_FALSE(atlas.Dirty());
  EXPECT_EQ(atlas.GlyphCount(), 1U);
  const auto larger = atlas.Lookup(*face, shaped.glyphs.front().glyph, 32.0F);
  ASSERT_TRUE(larger.ok());
  EXPECT_GT(larger->width, first->width);
}

TEST(FontFaceTest, SyntheticBoldThickensAndSyntheticItalicShearsTheGlyph) {
  const std::unique_ptr<FontFace> face = *FontFace::Create(EmbeddedFontData());
  const std::uint32_t glyph =
      Shaper().Shape("H", TextDirection::kLeftToRight).glyphs.front().glyph;
  const auto ink = [](const GlyphBitmap& bitmap) {
    std::uint64_t total = 0;
    for (const std::uint8_t value : bitmap.pixels) {
      total += value;
    }
    return total;
  };
  const auto regular = face->Rasterise(glyph, 40.0F);
  const auto bold = face->Rasterise(glyph, 40.0F, GlyphStyle{.bold = true});
  const auto italic = face->Rasterise(glyph, 40.0F, GlyphStyle{.italic = true});
  ASSERT_TRUE(regular.has_value());
  ASSERT_TRUE(bold.has_value());
  ASSERT_TRUE(italic.has_value());
  EXPECT_GT(ink(*bold), ink(*regular) + (ink(*regular) / 10));
  EXPECT_GE(bold->width, regular->width);
  EXPECT_GT(italic->width, regular->width);
  EXPECT_EQ(italic->height, regular->height);
  const auto top_centre = [](const GlyphBitmap& bitmap) {
    std::uint64_t weighted = 0;
    std::uint64_t total = 0;
    for (int column = 0; column < bitmap.width; ++column) {
      const auto value = bitmap.pixels.at(static_cast<std::size_t>(column));
      weighted += static_cast<std::uint64_t>(value) *
                  static_cast<std::uint64_t>(bitmap.left + column);
      total += value;
    }
    return static_cast<double>(weighted) / static_cast<double>(total);
  };
  const auto bottom_centre = [](const GlyphBitmap& bitmap) {
    const auto row = static_cast<std::size_t>(bitmap.height - 1) *
                     static_cast<std::size_t>(bitmap.width);
    std::uint64_t weighted = 0;
    std::uint64_t total = 0;
    for (int column = 0; column < bitmap.width; ++column) {
      const auto value =
          bitmap.pixels.at(row + static_cast<std::size_t>(column));
      weighted += static_cast<std::uint64_t>(value) *
                  static_cast<std::uint64_t>(bitmap.left + column);
      total += value;
    }
    return static_cast<double>(weighted) / static_cast<double>(total);
  };
  EXPECT_GT(top_centre(*italic) - bottom_centre(*italic),
            top_centre(*regular) - bottom_centre(*regular) + 3.0);
  const auto both =
      face->Rasterise(glyph, 40.0F, GlyphStyle{.bold = true, .italic = true});
  ASSERT_TRUE(both.has_value());
  EXPECT_GT(both->width, bold->width);
}

TEST(FontFaceTest, SidewaysGlyphsTurnAQuarterClockwise) {
  const std::unique_ptr<FontFace> face = *FontFace::Create(EmbeddedFontData());
  const std::uint32_t glyph =
      Shaper().Shape("L", TextDirection::kLeftToRight).glyphs.front().glyph;
  const auto upright = face->Rasterise(glyph, 60.0F);
  const auto turned =
      face->Rasterise(glyph, 60.0F, GlyphStyle{.sideways = true});
  ASSERT_TRUE(upright.has_value());
  ASSERT_TRUE(turned.has_value());
  EXPECT_NEAR(turned->width, upright->height, 1);
  EXPECT_NEAR(turned->height, upright->width, 1);
  const auto row_ink = [](const GlyphBitmap& bitmap, int row) {
    std::uint64_t total = 0;
    std::uint64_t weighted = 0;
    for (int column = 0; column < bitmap.width; ++column) {
      const auto value =
          bitmap.pixels.at((static_cast<std::size_t>(row) *
                            static_cast<std::size_t>(bitmap.width)) +
                           static_cast<std::size_t>(column));
      total += value;
      weighted += static_cast<std::uint64_t>(value) *
                  static_cast<std::uint64_t>(column);
    }
    return std::pair{total, total == 0 ? 0.0
                                       : static_cast<double>(weighted) /
                                             static_cast<double>(total)};
  };
  const auto top = row_ink(*turned, 0);
  const auto bottom = row_ink(*turned, turned->height - 1);
  EXPECT_GT(top.first, 2 * bottom.first);
  EXPECT_LT(bottom.second, top.second - 5.0);
}

TEST(GlyphAtlasTest, CachesEachSyntheticStyleSeparately) {
  const std::unique_ptr<FontFace> face = *FontFace::Create(EmbeddedFontData());
  GlyphAtlas atlas(256);
  const std::uint32_t glyph =
      Shaper().Shape("H", TextDirection::kLeftToRight).glyphs.front().glyph;
  const auto regular = atlas.Lookup(*face, glyph, 16.0F);
  const auto bold = atlas.Lookup(*face, glyph, 16.0F, 0, {.bold = true});
  const auto italic = atlas.Lookup(*face, glyph, 16.0F, 0, {.italic = true});
  const auto sideways =
      atlas.Lookup(*face, glyph, 16.0F, 0, {.sideways = true});
  ASSERT_TRUE(regular.ok());
  ASSERT_TRUE(sideways.ok());
  EXPECT_NE(sideways->u0, regular->u0);
  ASSERT_TRUE(bold.ok());
  ASSERT_TRUE(italic.ok());
  EXPECT_EQ(atlas.GlyphCount(), 4U);
  EXPECT_NE(regular->u0, bold->u0);
  EXPECT_NE(bold->u0, italic->u0);
  const auto again = atlas.Lookup(*face, glyph, 16.0F, 0, {.bold = true});
  ASSERT_TRUE(again.ok());
  EXPECT_EQ(again->u0, bold->u0);
  EXPECT_EQ(atlas.GlyphCount(), 4U);
}

TEST(GlyphAtlasTest, ReportsFullnessAndRecoversAfterReset) {
  const std::unique_ptr<FontFace> face = *FontFace::Create(EmbeddedFontData());
  GlyphAtlas atlas(32);
  const ShapedText shaped = Shaper().Shape("HW", TextDirection::kLeftToRight);
  EXPECT_TRUE(atlas.Lookup(*face, shaped.glyphs.at(0).glyph, 20.0F).ok());
  EXPECT_FALSE(atlas.Lookup(*face, shaped.glyphs.at(1).glyph, 28.0F).ok());
  atlas.Reset();
  EXPECT_EQ(atlas.GlyphCount(), 0U);
  EXPECT_TRUE(atlas.Lookup(*face, shaped.glyphs.at(1).glyph, 20.0F).ok());
}

TEST(GlyphAtlasTest, ABlurBelowTheCacheQuantumKeepsTheSharpGlyph) {
  const std::unique_ptr<FontFace> face = *FontFace::Create(EmbeddedFontData());
  const std::uint32_t glyph =
      Shaper().Shape("H", TextDirection::kLeftToRight).glyphs.front().glyph;
  const auto sharp = face->Rasterise(glyph, 16.0F);
  ASSERT_TRUE(sharp.has_value());
  GlyphAtlas atlas(32);
  ASSERT_TRUE(atlas.Lookup(*face, glyph, 16.0F, 0, {}, 1e-30F).ok());
  const auto entry = atlas.Lookup(*face, glyph, 16.0F);
  ASSERT_TRUE(entry.ok());
  EXPECT_EQ(entry->width, sharp->width);
  EXPECT_EQ(entry->height, sharp->height);
  EXPECT_EQ(atlas.GlyphCount(), 1U);
}

TEST(GlyphAtlasTest, RejectsInvalidSizesBeforeQuantisingOrRasterising) {
  const auto face = FontFace::Create(EmbeddedFontData());
  ASSERT_TRUE(face.ok());
  GlyphAtlas atlas(32);
  for (const float size : {0.0F, -1.0F, std::numeric_limits<float>::infinity(),
                           std::numeric_limits<float>::quiet_NaN(),
                           std::numeric_limits<float>::max()}) {
    EXPECT_FALSE((*face)->Rasterise(0, size));
    EXPECT_TRUE(
        absl::IsInvalidArgument(atlas.Lookup(**face, 0, size).status()));
  }
  EXPECT_EQ(atlas.GlyphCount(), 0U);
}

TEST(IconTest, MapsTokensAndFallsBackToADot) {
  EXPECT_EQ(IconFromToken("icon.play"), IconId::kPlay);
  EXPECT_EQ(IconFromToken("icon.volume_off"), IconId::kVolumeOff);
  EXPECT_EQ(IconFromToken("icon.volume"), IconId::kVolumeOn);
  EXPECT_EQ(IconFromToken("icon.seek"), IconId::kSeek);
  EXPECT_EQ(IconFromToken("icon.pip"), IconId::kPip);
  EXPECT_EQ(IconFromToken("icon.captions"), IconId::kCaptions);
  EXPECT_EQ(IconFromToken("icon.spinner"), IconId::kSpinner);
  EXPECT_EQ(IconFromToken("icon.error"), IconId::kError);
  EXPECT_EQ(IconFromToken("icon.something_custom"), IconId::kDot);
}

class IconAtlasTest : public ::testing::Test {
 protected:
  static IconSet Defaults() {
    absl::StatusOr<std::shared_ptr<const IconSet>> icons = DefaultIconSet();
    EXPECT_TRUE(icons.ok());
    return icons.ok() ? IconSet(**icons) : IconSet();
  }

  static std::uint8_t At(const IconCoverageAtlas& atlas, IconId icon,
                         double unit_x, double unit_y) {
    const IconAtlasRegion region = atlas.CellRegion(icon);
    const int scale = atlas.PixelsPerUnit();
    const int x = region.x + kIconCellPadding +
                  static_cast<int>(unit_x * static_cast<double>(scale));
    const int y = region.y + kIconCellPadding +
                  static_cast<int>(unit_y * static_cast<double>(scale));
    return atlas.Pixels().at((static_cast<std::size_t>(y) *
                              static_cast<std::size_t>(atlas.Width())) +
                             static_cast<std::size_t>(x));
  }
};

TEST_F(IconAtlasTest, EveryIconHasNamedCoverageAtItsCentreAndNoneInItsPadding) {
  for (const int scale : {2, 4, 6}) {
    const absl::StatusOr<IconCoverageAtlas> atlas =
        IconCoverageAtlas::Create(Defaults(), scale);
    ASSERT_TRUE(atlas.ok()) << atlas.status();
    for (std::size_t index = 0; index < kIconCount; ++index) {
      const auto icon = static_cast<IconId>(index);
      EXPECT_FALSE(IconName(icon).empty()) << index;
      const IconAtlasRegion region = atlas->CellRegion(icon);
      std::uint8_t maximum = 0;
      std::uint8_t minimum = 255;
      for (int row = 0; row < region.height; ++row) {
        for (int column = 0; column < region.width; ++column) {
          const std::uint8_t value =
              atlas->Pixels().at((static_cast<std::size_t>(region.y + row) *
                                  static_cast<std::size_t>(atlas->Width())) +
                                 static_cast<std::size_t>(region.x + column));
          maximum = std::max(maximum, value);
          minimum = std::min(minimum, value);
          const bool padding = row < kIconCellPadding ||
                               column < kIconCellPadding ||
                               row >= region.height - kIconCellPadding ||
                               column >= region.width - kIconCellPadding;
          if (padding) {
            EXPECT_EQ(value, 0) << index;
          }
        }
      }
      EXPECT_EQ(maximum, 255) << index << " at " << scale;
      EXPECT_EQ(minimum, 0) << index << " at " << scale;
    }
    EXPECT_FALSE(atlas->DirtyRegion().has_value());
  }
}

TEST_F(IconAtlasTest, CellsTileTheAtlasWithoutOverlap) {
  const absl::StatusOr<IconCoverageAtlas> atlas =
      IconCoverageAtlas::Create(Defaults(), 2);
  ASSERT_TRUE(atlas.ok());
  EXPECT_EQ(atlas->CellSize(), (kIconGridUnits * 2) + (2 * kIconCellPadding));
  EXPECT_EQ(atlas->Width(), kIconCellsPerRow * atlas->CellSize());
  EXPECT_EQ(atlas->Height() % atlas->CellSize(), 0);
  EXPECT_EQ(atlas->Pixels().size(),
            static_cast<std::size_t>(atlas->Width()) *
                static_cast<std::size_t>(atlas->Height()));
  for (std::size_t index = 0; index < kIconCount; ++index) {
    const IconAtlasCell cell = atlas->Cell(static_cast<IconId>(index));
    const IconAtlasRegion region =
        atlas->CellRegion(static_cast<IconId>(index));
    EXPECT_FLOAT_EQ(cell.u0 * static_cast<float>(atlas->Width()),
                    static_cast<float>(region.x));
    EXPECT_FLOAT_EQ(cell.v1 * static_cast<float>(atlas->Height()),
                    static_cast<float>(region.y + region.height));
  }
  const auto glyph = static_cast<float>(kIconGridUnits * 2);
  EXPECT_FLOAT_EQ(atlas->CellScale(),
                  static_cast<float>(atlas->CellSize()) / glyph);
}

TEST_F(IconAtlasTest, ThePlayTriangleIsFilledAndAntiAliasedOnItsEdge) {
  const absl::StatusOr<IconCoverageAtlas> atlas =
      IconCoverageAtlas::Create(Defaults(), 4);
  ASSERT_TRUE(atlas.ok());
  EXPECT_EQ(At(*atlas, IconId::kPlay, 10.0, 12.0), 255);
  EXPECT_EQ(At(*atlas, IconId::kPlay, 21.5, 12.0), 0);
  EXPECT_EQ(At(*atlas, IconId::kPlay, 2.0, 2.0), 0);
  bool partial = false;
  for (const std::uint8_t value : atlas->Pixels()) {
    partial = partial || (value > 0 && value < 255);
  }
  EXPECT_TRUE(partial);
}

TEST_F(IconAtlasTest, PixelsPerUnitFollowsTheDensityAndIsBounded) {
  EXPECT_EQ(IconPixelsPerUnit(1.0F), kIconSupersample);
  EXPECT_EQ(IconPixelsPerUnit(1.25F), 2 * kIconSupersample);
  EXPECT_EQ(IconPixelsPerUnit(2.0F), 2 * kIconSupersample);
  EXPECT_EQ(IconPixelsPerUnit(3.0F), 3 * kIconSupersample);
  EXPECT_EQ(IconPixelsPerUnit(0.0F), kIconSupersample);
  EXPECT_EQ(IconPixelsPerUnit(-4.0F), kIconSupersample);
  EXPECT_EQ(IconPixelsPerUnit(100.0F), kIconMaxDensity * kIconSupersample);
  EXPECT_EQ(IconPixelsPerUnit(std::numeric_limits<float>::quiet_NaN()),
            kIconSupersample);
  EXPECT_EQ(IconPixelsPerUnit(std::numeric_limits<float>::infinity()),
            kIconSupersample);
}

TEST_F(IconAtlasTest, RejectsBadScalesAndIncompleteThemes) {
  EXPECT_FALSE(IconCoverageAtlas::Create(Defaults(), 0).ok());
  EXPECT_FALSE(IconCoverageAtlas::Create(Defaults(), 1000).ok());
  IconSet incomplete = Defaults();
  incomplete.erase("play");
  const absl::StatusOr<IconCoverageAtlas> atlas =
      IconCoverageAtlas::Create(incomplete, 2);
  ASSERT_FALSE(atlas.ok());
  EXPECT_TRUE(absl::IsNotFound(atlas.status()));
}

TEST_F(IconAtlasTest, ACurvedStrokedDashedGradientClippedIconIsDrawn) {
  const absl::StatusOr<umbra::theme::SvgIcon> icon = umbra::theme::ReadSvgIcon(
      "<svg viewBox=\"0 0 24 24\"><defs>"
      "<clipPath id=\"c\"><path d=\"M 0 0 L 24 0 L 24 12 L 0 12 Z\"/>"
      "</clipPath>"
      "<linearGradient id=\"g\"><stop offset=\"0\" "
      "stop-opacity=\"1\"/><stop offset=\"1\" stop-opacity=\"1\"/>"
      "</linearGradient></defs>"
      "<g clip-path=\"url(#c)\"><path d=\"M 12 2 C 18 2 22 6 22 12 "
      "C 22 18 18 22 12 22 C 6 22 2 18 2 12 C 2 6 6 2 12 2 Z\" "
      "fill=\"none\" stroke=\"url(#g)\" stroke-width=\"3\" "
      "stroke-dasharray=\"4 2\"/></g></svg>");
  ASSERT_TRUE(icon.ok()) << icon.status();
  IconSet icons = Defaults();
  icons.insert_or_assign("play", *icon);
  const absl::StatusOr<IconCoverageAtlas> atlas =
      IconCoverageAtlas::Create(icons, 4);
  ASSERT_TRUE(atlas.ok()) << atlas.status();
  const IconAtlasRegion region = atlas->CellRegion(IconId::kPlay);
  const int middle =
      region.y + kIconCellPadding + (12 * atlas->PixelsPerUnit());
  std::size_t top = 0;
  std::size_t bottom = 0;
  std::size_t partial = 0;
  for (int row = region.y; row < region.y + region.height; ++row) {
    for (int column = region.x; column < region.x + region.width; ++column) {
      const std::uint8_t value =
          atlas->Pixels().at((static_cast<std::size_t>(row) *
                              static_cast<std::size_t>(atlas->Width())) +
                             static_cast<std::size_t>(column));
      (row < middle ? top : bottom) += value > 0 ? 1 : 0;
      partial += value > 0 && value < 255 ? 1 : 0;
    }
  }
  EXPECT_GT(top, 100U);
  EXPECT_EQ(bottom, 0U);
  EXPECT_GT(partial, 0U);
  EXPECT_EQ(At(*atlas, IconId::kPlay, 12.0, 12.0), 0);
}

TEST_F(IconAtlasTest, RedrawReplacesOneCellAndReportsOnlyThatRegion) {
  absl::StatusOr<IconCoverageAtlas> atlas =
      IconCoverageAtlas::Create(Defaults(), 2);
  ASSERT_TRUE(atlas.ok());
  const std::vector<std::uint8_t> before = atlas->Pixels();
  const absl::StatusOr<umbra::theme::SvgIcon> square =
      umbra::theme::ReadSvgIcon(
          "<svg viewBox=\"0 0 24 24\"><path d=\"M 0 0 L 24 0 L 24 24 L 0 24 "
          "Z\"/></svg>");
  ASSERT_TRUE(square.ok());
  ASSERT_TRUE(atlas->Redraw(IconId::kPause, *square).ok());
  ASSERT_TRUE(atlas->DirtyRegion().has_value());
  EXPECT_EQ(*atlas->DirtyRegion(), atlas->CellRegion(IconId::kPause));
  EXPECT_EQ(At(*atlas, IconId::kPause, 0.5, 0.5), 255);
  const IconAtlasRegion region = atlas->CellRegion(IconId::kPause);
  for (std::size_t offset = 0; offset < before.size(); ++offset) {
    const auto x =
        static_cast<int>(offset % static_cast<std::size_t>(atlas->Width()));
    const auto y =
        static_cast<int>(offset / static_cast<std::size_t>(atlas->Width()));
    const bool inside = x >= region.x && x < region.x + region.width &&
                        y >= region.y && y < region.y + region.height;
    if (!inside) {
      ASSERT_EQ(atlas->Pixels()[offset], before[offset]) << offset;
    }
  }
  ASSERT_TRUE(atlas->Redraw(IconId::kPlay, *square).ok());
  const IconAtlasRegion merged = *atlas->DirtyRegion();
  EXPECT_LE(merged.x, atlas->CellRegion(IconId::kPlay).x);
  EXPECT_GE(merged.x + merged.width,
            atlas->CellRegion(IconId::kPause).x + atlas->CellSize());
  atlas->ClearDirty();
  EXPECT_FALSE(atlas->DirtyRegion().has_value());
  EXPECT_FALSE(atlas->Redraw(static_cast<IconId>(kIconCount), *square).ok());
}

TEST(StringsTest, SelectorsAcceptWhitespaceAfterTheLastBranch) {
  const std::vector<umbra::ui::TextArg> args = {
      umbra::ui::TextArg{.name = "seconds", .value = std::int64_t{2}}};
  EXPECT_EQ(
      FormatPattern("{seconds, plural, one {# second} other {# seconds} }",
                    args, Locale::kEnglish),
      "2 seconds");
  EXPECT_EQ(
      FormatPattern("{seconds, plural,\n one {# second}\n other {# seconds}\n}",
                    args, Locale::kEnglish),
      "2 seconds");
  EXPECT_EQ(
      FormatPattern(
          "{seconds, plural, one {# second} other {# seconds} \t\n}",
          {umbra::ui::TextArg{.name = "seconds", .value = std::int64_t{1}}},
          Locale::kEnglish),
      "1 second");
  EXPECT_EQ(FormatPattern("{seconds, plural, one {# секунду} few {# секунды} "
                          "many {# секунд} other {# секунды} }",
                          args, Locale::kRussian),
            "2 секунды");
}

TEST(ClockTextTest, LiveStreamsShowTheDistanceBehindTheEdgeOnly) {
  const StringCatalogue english;
  umbra::ui::SeekBarSection seek_bar;
  seek_bar.live = true;
  seek_bar.window_start_us = 0;
  seek_bar.window_end_us = 600'000'000;
  seek_bar.at_live_edge = false;
  seek_bar.live_offset_us = -42'000'000;
  EXPECT_EQ(ClockText(seek_bar, 558'000'000, english, false), "-0:42");
  EXPECT_EQ(ClockText(seek_bar, 558'500'000, english, false), "-0:42");
  EXPECT_EQ(ClockText(seek_bar, 558'500'001, english, false), "-0:41");
  EXPECT_EQ(ClockText(seek_bar, 600'000'000, english, false), "-0:00");
  EXPECT_EQ(ClockText(seek_bar, 700'000'000, english, false), "-0:00");
  seek_bar.window_end_us = 4'000'000'000;
  EXPECT_EQ(ClockText(seek_bar, 0, english, false), "-1:06:40");
  seek_bar.at_live_edge = true;
  seek_bar.live_offset_us.reset();
  EXPECT_EQ(ClockText(seek_bar, 3'999'000'000, english, false), "");
}

TEST(ClockTextTest, GrowingLiveStreamsShowElapsedTimeAtTheEdge) {
  const StringCatalogue english;
  umbra::ui::SeekBarSection seek_bar;
  seek_bar.live = true;
  seek_bar.at_live_edge = true;
  seek_bar.window_start_us = 10'000'000;
  seek_bar.window_end_us = 1'223'000'000;
  seek_bar.live_offset_us = 1'213'000'000;
  EXPECT_EQ(ClockText(seek_bar, 1'222'000'000, english, false), "20:13");
  seek_bar.at_live_edge = false;
  seek_bar.live_offset_us = -1'213'000'000;
  EXPECT_EQ(ClockText(seek_bar, 10'000'000, english, false), "-20:13");
}

TEST(ClockTextTest, LiveStreamsWithoutEnoughRewindNeverShowTime) {
  const StringCatalogue english;
  umbra::ui::SeekBarSection seek_bar;
  seek_bar.live = true;
  seek_bar.window_end_us = 29'999'999;
  EXPECT_EQ(ClockText(seek_bar, 0, english, false), "");
  seek_bar.at_live_edge = true;
  EXPECT_EQ(ClockText(seek_bar, 29'999'999, english, false), "");
}

TEST(ClockTextTest, LiveReservationUsesTheWholeWindowWithZeroedDigits) {
  const StringCatalogue english;
  umbra::ui::SeekBarSection seek_bar;
  seek_bar.live = true;
  seek_bar.window_start_us = 100'000'000;
  seek_bar.window_end_us = 760'000'000;
  seek_bar.at_live_edge = true;
  EXPECT_EQ(ClockText(seek_bar, 0, english, true), "-00:00");
  seek_bar.window_end_us = 4'000'000'000;
  EXPECT_EQ(ClockText(seek_bar, 0, english, true), "-0:00:00");
}

TEST(StringsTest, FormatsClocksAndPlaceholders) {
  EXPECT_EQ(FormatClock(0, false), "0:00");
  EXPECT_EQ(FormatClock(75'000'000, false), "1:15");
  EXPECT_EQ(FormatClock(3'725'000'000, false), "1:02:05");
  const StringCatalogue english;
  EXPECT_EQ(
      english.Resolve(
          "error.message",
          {umbra::ui::TextArg{.name = "category",
                              .value = std::string("network")},
           umbra::ui::TextArg{.name = "code", .value = std::int64_t{1001}}}),
      "Network error 1001.");
  EXPECT_EQ(english.Resolve("error.message",
                            {umbra::ui::TextArg{.name = "category",
                                                .value = std::string("decode")},
                             umbra::ui::TextArg{.name = "code",
                                                .value = std::int64_t{4001}}}),
            "Decoder error 4001.");
  EXPECT_EQ(
      english.Resolve(
          "value.time_of_total",
          {umbra::ui::TextArg{.name = "elapsed_s", .value = std::int64_t{1}},
           umbra::ui::TextArg{.name = "total_s", .value = std::int64_t{2}}}),
      "1 second of 2 seconds");
  EXPECT_EQ(
      english.Resolve(
          "value.time_of_total",
          {umbra::ui::TextArg{.name = "elapsed_s", .value = std::int64_t{65}},
           umbra::ui::TextArg{.name = "total_s", .value = std::int64_t{3600}}}),
      "65 seconds of 3600 seconds");
  EXPECT_EQ(
      english.Resolve(
          "value.time_of_total",
          {umbra::ui::TextArg{.name = "elapsed_s", .value = std::int64_t{-1}},
           umbra::ui::TextArg{.name = "total_s", .value = std::int64_t{2}}}),
      "-1 second of 2 seconds");
  EXPECT_EQ(english.Resolve("announce.seeked",
                            {umbra::ui::TextArg{.name = "position_s",
                                                .value = std::int64_t{1}}}),
            "Playback position changed to 1 second");
  EXPECT_EQ(english.Resolve("announce.error",
                            {umbra::ui::TextArg{.name = "code",
                                                .value = std::int64_t{1001}}}),
            "Playback error 1001");
  EXPECT_EQ(
      StringCatalogue(Locale::kPseudoAccented)
          .Resolve(
              "ad.pod_position",
              {umbra::ui::TextArg{.name = "index", .value = std::int64_t{2}},
               umbra::ui::TextArg{.name = "count", .value = std::int64_t{3}}}),
      "[Ád 2 óf 3 ~~~]");
  EXPECT_EQ(
      StringCatalogue(Locale::kPseudoMirrored)
          .Resolve(
              "ad.pod_position",
              {umbra::ui::TextArg{.name = "index", .value = std::int64_t{2}},
               umbra::ui::TextArg{.name = "count", .value = std::int64_t{3}}}),
      "[Ad 2 of 3]");
  EXPECT_EQ(english.Resolve("value.live",
                            {umbra::ui::TextArg{.name = "behind_s",
                                                .value = std::int64_t{1}}}),
            "Live, 1 second behind");
  EXPECT_EQ(english.Resolve("value.live",
                            {umbra::ui::TextArg{.name = "behind_s",
                                                .value = std::int64_t{101}}}),
            "Live, 101 seconds behind");
  EXPECT_EQ(english.Resolve("value.live",
                            {umbra::ui::TextArg{
                                .name = "behind_s",
                                .value = std::int64_t{9'007'199'254'740'993}}}),
            "Live, 9007199254740993 seconds behind");
  const StringCatalogue russian(Locale::kRussian);
  EXPECT_EQ(russian.Resolve("value.live",
                            {umbra::ui::TextArg{.name = "behind_s",
                                                .value = std::int64_t{5}}}),
            "Прямой эфир, отставание на 5 секунд");
  EXPECT_EQ(
      russian.Resolve(
          "value.time_of_total",
          {umbra::ui::TextArg{.name = "elapsed_s", .value = std::int64_t{1}},
           umbra::ui::TextArg{.name = "total_s", .value = std::int64_t{2}}}),
      "1 секунда из 2 секунд");
  EXPECT_EQ(
      russian.Resolve(
          "value.time_of_total",
          {umbra::ui::TextArg{.name = "elapsed_s", .value = std::int64_t{3}},
           umbra::ui::TextArg{.name = "total_s", .value = std::int64_t{5}}}),
      "3 секунды из 5 секунд");
  EXPECT_EQ(
      russian.Resolve(
          "value.time_of_total",
          {umbra::ui::TextArg{.name = "elapsed_s", .value = std::int64_t{11}},
           umbra::ui::TextArg{.name = "total_s", .value = std::int64_t{21}}}),
      "11 секунд из 21 секунды");
  EXPECT_EQ(
      russian.Resolve(
          "value.time_of_total",
          {umbra::ui::TextArg{.name = "elapsed_s", .value = std::int64_t{-2}},
           umbra::ui::TextArg{.name = "total_s", .value = std::int64_t{2}}}),
      "-2 секунды из 2 секунд");
  EXPECT_EQ(
      russian.Resolve(
          "value.time_of_total",
          {umbra::ui::TextArg{.name = "elapsed_s", .value = std::int64_t{-5}},
           umbra::ui::TextArg{.name = "total_s", .value = std::int64_t{2}}}),
      "-5 секунд из 2 секунд");
  EXPECT_EQ(russian.Resolve("announce.seeked",
                            {umbra::ui::TextArg{.name = "position_s",
                                                .value = std::int64_t{5}}}),
            "Позиция воспроизведения изменена на 5 секунд");
  const std::vector<std::pair<std::int64_t, std::string>> russian_forms{
      {0, "0 секунд из 1 секунды"},    {2, "2 секунды из 1 секунды"},
      {4, "4 секунды из 1 секунды"},   {5, "5 секунд из 1 секунды"},
      {14, "14 секунд из 1 секунды"},  {21, "21 секунда из 1 секунды"},
      {22, "22 секунды из 1 секунды"}, {25, "25 секунд из 1 секунды"},
  };
  for (const auto& [elapsed, expected] : russian_forms) {
    EXPECT_EQ(
        russian.Resolve(
            "value.time_of_total",
            {umbra::ui::TextArg{.name = "elapsed_s", .value = elapsed},
             umbra::ui::TextArg{.name = "total_s", .value = std::int64_t{1}}}),
        expected);
  }
  EXPECT_EQ(
      russian.Resolve(
          "value.time_of_total",
          {umbra::ui::TextArg{.name = "elapsed_s", .value = 1.5},
           umbra::ui::TextArg{.name = "total_s", .value = std::int64_t{1}}}),
      "1.5 секунды из 1 секунды");
}

TEST(InputTranslatorTest, LetterKeysUseSharedLowercaseBindings) {
  EXPECT_EQ(KeyName(SDLK_M, SDL_KMOD_NONE), "m");
  EXPECT_EQ(KeyName(SDLK_SPACE, SDL_KMOD_NONE), "Space");
  EXPECT_TRUE(
      umbra::ui::KeyToIntent(*KeyName(SDLK_M, SDL_KMOD_NONE)).has_value());
}

TEST(InputTranslatorTest, SeeksOnlyForAnEnabledDoubleClickOnTheVideo) {
  Layout layout;
  layout.viewport = Size{640.0F, 360.0F};
  const auto check = [&](const std::vector<std::string>& devices,
                         SDL_MouseID device, float first, float second,
                         int expected_steps) {
    InputTranslator translator;
    SDL_Event event{};
    event.button.button = SDL_BUTTON_LEFT;
    event.button.which = device;
    event.button.y = 30.0F;
    const auto click = [&](float x, std::uint8_t count) {
      event.button.x = x;
      event.button.clicks = count;
      event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
      static_cast<void>(
          translator.Translate(event, layout, true, false, devices));
      return Release(translator, event, layout, true, devices);
    };
    const auto initial = click(first, 1);
    const auto result = click(second, 2);
    ASSERT_EQ(initial.size(), 1U);
    const bool touch = device == SDL_TOUCH_MOUSEID;
    EXPECT_EQ(Contains<umbra::ui::TogglePlay>(initial), !touch);
    const bool restores_playback = !touch && expected_steps != 0;
    ASSERT_EQ(result.size(), restores_playback ? 2U : 1U);
    if (restores_playback) {
      EXPECT_TRUE(Contains<umbra::ui::TogglePlay>(result));
    }
    const auto& intent = std::get<umbra::ui::Intent>(result.back());
    if (expected_steps == 0) {
      EXPECT_FALSE(std::holds_alternative<umbra::ui::SeekSteps>(intent));
    } else {
      const auto* seek = std::get_if<umbra::ui::SeekSteps>(&intent);
      ASSERT_NE(seek, nullptr);
      EXPECT_EQ(seek->steps, expected_steps);
    }
  };
  check({"touch"}, SDL_TOUCH_MOUSEID, 30.0F, 30.0F, -1);
  check({"touch"}, 1U, 30.0F, 30.0F, 0);
  check({"desktop"}, 1U, 480.0F, 480.0F, 1);
  check({"desktop"}, 1U, 319.0F, 321.0F, 0);
  check({}, SDL_TOUCH_MOUSEID, 30.0F, 30.0F, 0);
}

TEST(InputTranslatorTest, SeeksForEveryPairInARunOfTaps) {
  Layout layout;
  layout.viewport = Size{640.0F, 360.0F};
  const std::vector<std::string> devices{"touch"};
  InputTranslator translator;
  SDL_Event event{};
  event.button.button = SDL_BUTTON_LEFT;
  event.button.which = SDL_TOUCH_MOUSEID;
  event.button.x = 480.0F;
  event.button.y = 30.0F;
  std::vector<bool> sought;
  for (std::uint8_t count = 1; count <= 4; ++count) {
    event.button.clicks = count;
    event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    static_cast<void>(
        translator.Translate(event, layout, true, false, devices));
    const auto released = Release(translator, event, layout, true, devices);
    sought.push_back(Contains<umbra::ui::SeekSteps>(released));
  }
  EXPECT_EQ(sought, (std::vector<bool>{false, true, false, true}));
}

TEST(InputTranslatorTest, TouchSeekUsesTheOuterRegionsAndRestoresChrome) {
  Layout layout;
  layout.viewport = Size{640.0F, 360.0F};
  const std::vector<std::string> devices{"touch"};
  for (const auto& [x, steps] :
       std::array<std::pair<float, int>, 5>{{{223.0F, -1},
                                             {224.0F, 0},
                                             {320.0F, 0},
                                             {416.0F, 0},
                                             {417.0F, 1}}}) {
    for (const bool initially_visible : {false, true}) {
      InputTranslator translator;
      SDL_Event event{};
      event.button.button = SDL_BUTTON_LEFT;
      event.button.which = SDL_TOUCH_MOUSEID;
      event.button.x = x;
      event.button.y = 30.0F;
      const auto tap = [&](std::uint8_t count, bool visible) {
        event.button.clicks = count;
        event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        static_cast<void>(
            translator.Translate(event, layout, visible, false, devices));
        return Release(translator, event, layout, visible, devices);
      };
      EXPECT_TRUE(
          Contains<umbra::ui::ToggleControls>(tap(1, initially_visible)));
      const auto second = tap(2, !initially_visible);
      if (steps == 0) {
        EXPECT_TRUE(Contains<umbra::ui::ToggleControls>(second));
        EXPECT_FALSE(Contains<umbra::ui::SeekSteps>(second));
      } else {
        ASSERT_EQ(second.size(), 1U);
        const auto& intent = std::get<umbra::ui::Intent>(second.front());
        const auto* seek = std::get_if<umbra::ui::SeekSteps>(&intent);
        ASSERT_NE(seek, nullptr);
        EXPECT_EQ(seek->steps, steps);
        EXPECT_EQ(seek->chrome_visible, initially_visible);
      }
    }
  }
}

TEST(InputTranslatorTest, TouchMotionDoesNotRevealControlsBeforeThePress) {
  Layout layout;
  layout.viewport = Size{640.0F, 360.0F};
  InputTranslator translator;
  SDL_Event event{};
  event.type = SDL_EVENT_MOUSE_MOTION;
  event.motion.which = SDL_TOUCH_MOUSEID;
  event.motion.x = 30.0F;
  event.motion.y = 30.0F;
  const auto touched = translator.Translate(event, layout, false, false, {});
  EXPECT_TRUE(touched.empty());
  event.motion.which = 0;
  const auto moved = translator.Translate(event, layout, false, false, {});
  ASSERT_EQ(moved.size(), 1U);
  const auto* intent = std::get_if<umbra::ui::Intent>(&moved.front());
  ASSERT_NE(intent, nullptr);
  EXPECT_TRUE(std::holds_alternative<umbra::ui::PointerActivity>(*intent));
}

TEST(InputTranslatorTest, OnlyAKeyPressAsksForFocusRings) {
  Layout layout;
  layout.viewport = Size{640.0F, 360.0F};
  InputTranslator translator;
  EXPECT_FALSE(translator.GetInteraction().keyboard);
  SDL_Event key{};
  key.type = SDL_EVENT_KEY_DOWN;
  key.key.key = SDLK_TAB;
  for (const std::uint32_t type :
       {SDL_EVENT_FINGER_DOWN, SDL_EVENT_MOUSE_BUTTON_DOWN}) {
    static_cast<void>(translator.Translate(key, layout, true));
    EXPECT_TRUE(translator.GetInteraction().keyboard);
    SDL_Event press{};
    press.type = type;
    static_cast<void>(translator.Translate(press, layout, true));
    EXPECT_FALSE(translator.GetInteraction().keyboard);
  }
}

TEST(InputTranslatorTest, AKeyTakesTheMenuOverFromThePointer) {
  Layout layout;
  layout.viewport = Size{640.0F, 360.0F};
  layout.menu.emplace();
  layout.menu->panel = {0, 0, 640, 360};
  layout.menu->rows.emplace_back().hit = {100, 100, 100, 30};
  InputTranslator translator;
  SDL_Event move{};
  move.type = SDL_EVENT_MOUSE_MOTION;
  move.motion.x = 120.0F;
  move.motion.y = 110.0F;
  SDL_Event key{};
  key.type = SDL_EVENT_KEY_DOWN;
  key.key.key = SDLK_DOWN;
  for (int round = 0; round < 2; ++round) {
    static_cast<void>(translator.Translate(move, layout, true));
    EXPECT_EQ(translator.GetInteraction().menu_row,
              std::optional<std::size_t>(0));
    static_cast<void>(translator.Translate(key, layout, true));
    EXPECT_FALSE(translator.GetInteraction().menu_row.has_value());
  }
}

TEST(InputTranslatorTest, SurfaceTapTogglesControlsOnlyOnFingerUp) {
  Layout layout;
  layout.viewport = Size{640.0F, 360.0F};
  for (const bool chrome_visible : {false, true}) {
    InputTranslator translator;
    SDL_Event event{};
    event.button.button = SDL_BUTTON_LEFT;
    event.button.which = SDL_TOUCH_MOUSEID;
    event.button.x = 30.0F;
    event.button.y = 30.0F;
    event.button.clicks = 1;
    event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    EXPECT_TRUE(translator.Translate(event, layout, chrome_visible).empty());
    const auto released =
        Release(translator, event, layout, chrome_visible, {});
    ASSERT_EQ(released.size(), 1U);
    EXPECT_TRUE(Contains<umbra::ui::ToggleControls>(released));
    EXPECT_TRUE(translator.UsingTouch());
    EXPECT_TRUE(translator.TouchKeepsTrackAwake());
  }
}

TEST(InputTranslatorTest, ATapOnTheCentrePlayButtonTogglesPlayback) {
  Layout layout;
  layout.viewport = Size{640.0F, 360.0F};
  CentrePlayLayout play;
  play.box = Rect{284.0F, 144.0F, 72.0F, 72.0F};
  SDL_Event event{};
  event.button.button = SDL_BUTTON_LEFT;
  event.button.which = SDL_TOUCH_MOUSEID;
  event.button.x = 320.0F;
  event.button.y = 180.0F;
  event.button.clicks = 1;
  for (const bool pressable : {false, true}) {
    for (const bool chrome_visible : {false, true}) {
      play.pressable = pressable;
      layout.centre_play = play;
      InputTranslator translator;
      event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
      static_cast<void>(translator.Translate(event, layout, chrome_visible));
      const auto released =
          Release(translator, event, layout, chrome_visible, {});
      ASSERT_EQ(released.size(), 1U);
      EXPECT_EQ(Contains<umbra::ui::TogglePlay>(released),
                pressable && chrome_visible);
      EXPECT_EQ(Contains<umbra::ui::ToggleControls>(released),
                !(pressable && chrome_visible));
    }
  }
}

TEST(InputTranslatorTest, TouchScrubTracksTheFingerThroughRelease) {
  Layout layout;
  layout.viewport = Size{640.0F, 360.0F};
  layout.provider_reserved = Rect{220.0F, 260.0F, 20.0F, 40.0F};
  layout.resting_seek_visible = true;
  ControlLayout seek;
  seek.id = umbra::ui::ControlId::kSeekBar;
  seek.hit = Rect{100.0F, 300.0F, 200.0F, 40.0F};
  seek.track = Rect{100.0F, 318.0F, 200.0F, 4.0F};
  seek.slider = true;
  layout.controls = {seek};

  InputTranslator translator;
  SDL_Event button{};
  button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  button.button.button = SDL_BUTTON_LEFT;
  button.button.which = SDL_TOUCH_MOUSEID;
  button.button.x = 150.0F;
  button.button.y = 290.0F;

  const auto pressed = translator.Translate(button, layout, false);
  ASSERT_EQ(pressed.size(), 1U);
  EXPECT_EQ(std::get<umbra::ui::ScrubBegin>(
                std::get<umbra::ui::Intent>(pressed.front()))
                .fraction,
            0.25);
  EXPECT_TRUE(translator.Dragging());
  EXPECT_TRUE(translator.TouchKeepsTrackAwake());
  layout.controls.front().track = Rect{110.0F, 318.0F, 80.0F, 4.0F};
  EXPECT_EQ(translator.TouchSeekFraction(layout), 0.5);
  layout.controls.front().track = seek.track;

  SDL_Event motion{};
  motion.type = SDL_EVENT_MOUSE_MOTION;
  motion.motion.which = 1;
  motion.motion.x = 100.0F;
  motion.motion.y = 320.0F;
  EXPECT_TRUE(translator.Translate(motion, layout, true).empty());
  motion.motion.which = SDL_TOUCH_MOUSEID;
  motion.motion.x = 150.0F;
  motion.motion.y = 250.0F;
  const auto vertical = translator.Translate(motion, layout, true);
  ASSERT_EQ(vertical.size(), 1U);
  EXPECT_EQ(std::get<umbra::ui::ScrubMove>(
                std::get<umbra::ui::Intent>(vertical.front()))
                .fraction,
            0.25);

  motion.motion.timestamp = 2'000'000'000;
  motion.motion.x = 200.0F;
  motion.motion.y = 280.0F;
  const auto moved = translator.Translate(motion, layout, true);
  ASSERT_EQ(moved.size(), 1U);
  EXPECT_EQ(
      std::get<umbra::ui::ScrubMove>(std::get<umbra::ui::Intent>(moved.front()))
          .fraction,
      0.5);

  motion.motion.x = 230.0F;
  EXPECT_TRUE(translator.Translate(motion, layout, true).empty());
  motion.motion.x = 250.0F;
  const auto last_touch = translator.Translate(motion, layout, true);
  ASSERT_EQ(last_touch.size(), 1U);
  EXPECT_EQ(std::get<umbra::ui::ScrubMove>(
                std::get<umbra::ui::Intent>(last_touch.front()))
                .fraction,
            0.75);
  motion.motion.which = 1;
  motion.motion.x = 200.0F;
  EXPECT_TRUE(translator.Translate(motion, layout, true).empty());

  button.type = SDL_EVENT_MOUSE_BUTTON_UP;
  button.button.x = 200.0F;
  EXPECT_TRUE(translator.Translate(button, layout, true).empty());
  SDL_Event finger{};
  finger.type = SDL_EVENT_FINGER_UP;
  finger.tfinger.x = 290.0F / layout.viewport.width;
  finger.tfinger.y = 280.0F / layout.viewport.height;
  const auto released = translator.Translate(finger, layout, true);
  ASSERT_EQ(released.size(), 1U);
  EXPECT_TRUE(Contains<umbra::ui::ScrubEnd>(released));
  EXPECT_FALSE(translator.Dragging());
  EXPECT_TRUE(translator.UsingTouch());
  EXPECT_FALSE(translator.TouchKeepsTrackAwake());
  EXPECT_FALSE(translator.GetInteraction().hover.has_value());
}

TEST(InputTranslatorTest, TouchSeekMarginsLeaveOtherControlsInCharge) {
  Layout layout;
  layout.viewport = Size{640.0F, 360.0F};
  ControlLayout seek;
  seek.id = umbra::ui::ControlId::kSeekBar;
  seek.hit = Rect{100.0F, 278.0F, 200.0F, 72.0F};
  seek.track = Rect{100.0F, 318.0F, 200.0F, 4.0F};
  seek.slider = true;
  ControlLayout play;
  play.id = umbra::ui::ControlId::kPlayPause;
  play.hit = Rect{150.0F, 280.0F, 40.0F, 20.0F};
  layout.controls = {play, seek};

  struct Case {
    Point point;
    bool seeks = false;
  };
  const std::array cases{
      Case{.point = {89.0F, 320.0F}, .seeks = true},
      Case{.point = {88.0F, 320.0F}, .seeks = false},
      Case{.point = {311.0F, 320.0F}, .seeks = true},
      Case{.point = {312.0F, 320.0F}, .seeks = false},
      Case{.point = {210.0F, 289.0F}, .seeks = true},
      Case{.point = {210.0F, 288.0F}, .seeks = false},
      Case{.point = {210.0F, 339.0F}, .seeks = true},
      Case{.point = {210.0F, 340.0F}, .seeks = false},
      Case{.point = {170.0F, 290.0F}, .seeks = false},
  };
  for (const Case& entry : cases) {
    SDL_Event press{};
    press.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    press.button.button = SDL_BUTTON_LEFT;
    press.button.which = SDL_TOUCH_MOUSEID;
    press.button.x = entry.point.x;
    press.button.y = entry.point.y;
    InputTranslator touch;
    EXPECT_EQ(
        Contains<umbra::ui::ScrubBegin>(touch.Translate(press, layout, true)),
        entry.seeks)
        << entry.point.x << ", " << entry.point.y;
  }

  SDL_Event mouse{};
  mouse.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  mouse.button.button = SDL_BUTTON_LEFT;
  mouse.button.x = 89.0F;
  mouse.button.y = 320.0F;
  InputTranslator translator;
  EXPECT_FALSE(Contains<umbra::ui::ScrubBegin>(
      translator.Translate(mouse, layout, true)));
}

TEST(InputTranslatorTest, EitherClockLabelCanCycleOnRelease) {
  Layout layout;
  layout.viewport = Size{640.0F, 360.0F};
  layout.band = Rect{0.0F, 300.0F, 640.0F, 60.0F};
  layout.time_box = Rect{20.0F, 310.0F, 55.0F, 30.0F};
  layout.secondary_time_box = Rect{540.0F, 310.0F, 55.0F, 30.0F};
  layout.clock_cycle = true;
  InputTranslator translator;
  SDL_Event button{};
  button.button.button = SDL_BUTTON_LEFT;
  button.button.which = 1;
  button.button.y = 320.0F;
  const auto click = [&](float start, float end) {
    button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    button.button.x = start;
    EXPECT_FALSE(Contains<umbra::ui::CycleTimeMode>(
        translator.Translate(button, layout, true)));
    button.button.x = end;
    return Release(translator, button, layout, true, {});
  };
  EXPECT_TRUE(Contains<umbra::ui::CycleTimeMode>(click(35.0F, 35.0F)));
  EXPECT_TRUE(Contains<umbra::ui::CycleTimeMode>(click(560.0F, 560.0F)));
  EXPECT_FALSE(Contains<umbra::ui::CycleTimeMode>(click(560.0F, 500.0F)));
  EXPECT_FALSE(Contains<umbra::ui::CycleTimeMode>(click(35.0F, 560.0F)));
  EXPECT_FALSE(Contains<umbra::ui::CycleTimeMode>(click(500.0F, 560.0F)));
  ControlLayout seek;
  seek.id = umbra::ui::ControlId::kSeekBar;
  seek.hit = Rect{80.0F, 300.0F, 450.0F, 56.0F};
  seek.track = Rect{80.0F, 318.0F, 450.0F, 4.0F};
  layout.controls = {seek};
  button.button.which = SDL_TOUCH_MOUSEID;
  EXPECT_TRUE(Contains<umbra::ui::CycleTimeMode>(click(73.0F, 73.0F)));
  layout.secondary_time_touch = Rect{535.0F, 305.0F, 65.0F, 40.0F};
  EXPECT_TRUE(Contains<umbra::ui::CycleTimeMode>(click(35.0F, 35.0F)));
  EXPECT_TRUE(Contains<umbra::ui::CycleTimeMode>(click(598.0F, 598.0F)));
  layout.clock_cycle = false;
  EXPECT_FALSE(Contains<umbra::ui::CycleTimeMode>(click(35.0F, 35.0F)));
}

TEST(InputTranslatorTest, MouseHoverAndTouchActivationCanAlternate) {
  Layout layout;
  layout.viewport = Size{640.0F, 360.0F};
  ControlLayout play;
  play.id = umbra::ui::ControlId::kPlayPause;
  play.hit = Rect{0.0F, 300.0F, 40.0F, 40.0F};
  layout.controls = {play};
  InputTranslator translator;
  SDL_Event button{};
  button.button.button = SDL_BUTTON_LEFT;
  button.button.which = SDL_TOUCH_MOUSEID;
  button.button.x = 20.0F;
  button.button.y = 320.0F;
  const auto touch = [&] {
    button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    static_cast<void>(translator.Translate(button, layout, true));
    EXPECT_FALSE(translator.GetInteraction().hover.has_value());
    const auto inputs = Release(translator, button, layout, true, {});
    ASSERT_EQ(inputs.size(), 1U);
    EXPECT_TRUE(Contains<umbra::ui::Activate>(inputs));
    EXPECT_TRUE(translator.UsingTouch());
    EXPECT_FALSE(translator.GetInteraction().pressed.has_value());
  };
  touch();

  SDL_Event mouse{};
  mouse.type = SDL_EVENT_MOUSE_MOTION;
  mouse.motion.which = 1;
  mouse.motion.x = 20.0F;
  mouse.motion.y = 320.0F;
  EXPECT_TRUE(Contains<umbra::ui::PointerActivity>(
      translator.Translate(mouse, layout, true)));
  EXPECT_FALSE(translator.UsingTouch());
  EXPECT_EQ(translator.GetInteraction().hover, play.id);
  touch();
}

Layout LayoutWithVolumeButton() {
  using umbra::ui::ControlId;
  Layout layout;
  layout.viewport = Size{640.0F, 360.0F};
  layout.volume_available = true;
  ControlLayout mute;
  mute.id = ControlId::kMute;
  mute.hit = Rect{200, 300, 40, 40};
  layout.controls = {mute};
  return layout;
}

TEST(InputTranslatorTest, MacVolumeWheelClosesFromTheEndOfTheGesture) {
  using umbra::ui::ControlId;
  Layout layout = LayoutWithVolumeButton();
  ControlLayout volume;
  volume.id = ControlId::kVolume;
  volume.hit = Rect{245, 300, 96, 40};
  volume.track = Rect{245, 318, 96, 4};
  layout.closed_volume = volume;
  InputTranslator translator;
  translator.RevealVolume(0);
  const TouchWheel wheel{.position = {220, 320},
                         .motion = {24, 0},
                         .time_ns = 1'000'000'000,
                         .finger = true,
                         .lift = false,
                         .momentum = false};
  const auto target = translator.TouchWheelTarget(wheel, layout, true);
  ASSERT_EQ(target, ControlId::kVolume);
  std::vector<umbra::ui::Input> inputs;
  ASSERT_TRUE(translator.TranslateTouchWheel(wheel, layout, target, 1'000'000,
                                             .5, inputs));
  ASSERT_TRUE(Contains<umbra::ui::SetVolume>(inputs));
  EXPECT_FALSE(translator.ExpireVolume(1'200'000));
  translator.EndScroll(inputs, 1'420'000);
  EXPECT_FALSE(translator.ExpireVolume(3'619'999));
  EXPECT_TRUE(translator.ExpireVolume(3'620'000));
}

TEST(InputTranslatorTest, WindowLeaveSignalsPlayerExitFromPictureAndControls) {
  Layout layout = LayoutWithVolumeButton();
  ControlLayout seek;
  seek.id = umbra::ui::ControlId::kSeekBar;
  seek.hit = Rect{0, 244, 640, 44};
  seek.track = Rect{0, 264, 640, 4};
  layout.controls.push_back(seek);
  layout.volume_hover = Rect{200, 160, 40, 180};
  for (const Point point :
       {Point{50, 50}, Point{220, 320}, Point{100, 265}, Point{220, 200}}) {
    InputTranslator translator;
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.which = 1;
    event.motion.x = point.x;
    event.motion.y = point.y;
    static_cast<void>(translator.Translate(event, layout, true));
    event = {};
    event.type = SDL_EVENT_WINDOW_MOUSE_LEAVE;
    EXPECT_TRUE(Contains<umbra::ui::PointerLeftPlayer>(
        translator.Translate(event, layout, true)));
    event.type = SDL_EVENT_WINDOW_MOUSE_ENTER;
    EXPECT_TRUE(Contains<umbra::ui::PointerEnteredPlayer>(
        translator.Translate(event, layout, true)));
  }
}

TEST(InputTranslatorTest, WindowLeaveUsesTheShortTimerAndReentryCancelsIt) {
  Layout layout = LayoutWithVolumeButton();
  ControlLayout seek;
  seek.id = umbra::ui::ControlId::kSeekBar;
  seek.hit = Rect{0, 244, 640, 44};
  seek.track = Rect{0, 264, 640, 4};
  layout.controls.push_back(seek);
  layout.volume_hover = Rect{200, 160, 40, 180};
  for (const Point point :
       {Point{50, 50}, Point{220, 320}, Point{100, 265}, Point{220, 200}}) {
    for (const bool reenter : {false, true}) {
      umbra::ui::UiConfig config;
      config.auto_hide_ms = 2500;
      testing::DriverHarness harness(config);
      testing::Playing(harness);
      InputTranslator translator;
      const auto send = [&](const SDL_Event& event) {
        for (auto& input : translator.Translate(event, layout, true)) {
          harness.Driver().Dispatch(std::move(input));
        }
      };
      SDL_Event event{};
      event.type = SDL_EVENT_MOUSE_MOTION;
      event.motion.which = 1;
      event.motion.x = point.x;
      event.motion.y = point.y;
      send(event);
      event = {};
      event.type = SDL_EVENT_WINDOW_MOUSE_LEAVE;
      send(event);
      harness.AdvanceMillis(499);
      EXPECT_FALSE(std::holds_alternative<umbra::ui::chrome::Hidden>(
          harness.Driver().State().chrome));
      if (reenter) {
        event.type = SDL_EVENT_WINDOW_MOUSE_ENTER;
        send(event);
      }
      harness.AdvanceMillis(1);
      EXPECT_EQ(std::holds_alternative<umbra::ui::chrome::Hidden>(
                    harness.Driver().State().chrome),
                !reenter);
      if (reenter) {
        harness.AdvanceMillis(2499);
        EXPECT_TRUE(std::holds_alternative<umbra::ui::chrome::Hidden>(
            harness.Driver().State().chrome));
      }
    }
  }
}

TEST(InputTranslatorTest, VolumeDragDefersPlayerLeaveUntilReleaseOutside) {
  Layout layout;
  layout.viewport = Size{640, 360};
  layout.volume_available = true;
  ControlLayout volume;
  volume.id = umbra::ui::ControlId::kVolume;
  volume.slider = true;
  volume.hit = Rect{100, 100, 104, 104};
  volume.track = Rect{102, 150, 100, 4};
  layout.controls = {volume};
  layout.volume_hover = volume.hit;
  for (const bool reenter : {false, true}) {
    InputTranslator translator;
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.which = 1;
    event.motion.x = 127;
    event.motion.y = 151;
    static_cast<void>(translator.Translate(event, layout, true));
    event = {};
    event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    event.button.button = SDL_BUTTON_LEFT;
    event.button.which = 1;
    event.button.x = 127;
    event.button.y = 151;
    static_cast<void>(translator.Translate(event, layout, true));
    ASSERT_TRUE(translator.Dragging());
    SDL_Event leave{};
    leave.type = SDL_EVENT_WINDOW_MOUSE_LEAVE;
    const auto left = translator.Translate(leave, layout, true);
    EXPECT_FALSE(Contains<umbra::ui::PointerLeftPlayer>(left));
    EXPECT_FALSE(Contains<umbra::ui::PointerLeft>(left));
    if (reenter) {
      leave.type = SDL_EVENT_WINDOW_MOUSE_ENTER;
      EXPECT_TRUE(Contains<umbra::ui::PointerEnteredPlayer>(
          translator.Translate(leave, layout, true)));
    }
    event.type = SDL_EVENT_MOUSE_BUTTON_UP;
    event.button.x = reenter ? 127 : 700;
    const auto released = translator.Translate(event, layout, true);
    EXPECT_EQ(Contains<umbra::ui::PointerLeftPlayer>(released), !reenter);
    EXPECT_FALSE(translator.Dragging());
  }
}

TEST(InputTranslatorTest, DragOutsideHidesOnlyAfterReleaseAndDelay) {
  for (const bool volume_drag : {false, true}) {
    Layout layout;
    layout.viewport = Size{640, 360};
    layout.volume_available = true;
    ControlLayout control;
    control.id = volume_drag ? umbra::ui::ControlId::kVolume
                             : umbra::ui::ControlId::kSeekBar;
    control.slider = true;
    control.hit = Rect{100, 100, 104, 104};
    control.track = Rect{102, 150, 100, 4};
    layout.controls = {control};
    if (volume_drag) {
      layout.volume_hover = control.hit;
    }
    umbra::ui::UiConfig config;
    config.auto_hide_ms = 2500;
    testing::DriverHarness harness(config);
    testing::Playing(harness);
    InputTranslator translator;
    const auto send = [&](const SDL_Event& event) {
      for (auto& input : translator.Translate(event, layout, true)) {
        harness.Driver().Dispatch(std::move(input));
      }
    };
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.which = 1;
    event.motion.x = 127;
    event.motion.y = 151;
    send(event);
    event = {};
    event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    event.button.which = 1;
    event.button.button = SDL_BUTTON_LEFT;
    event.button.x = 127;
    event.button.y = 151;
    send(event);
    ASSERT_TRUE(translator.Dragging());
    event = {};
    event.type = SDL_EVENT_WINDOW_MOUSE_LEAVE;
    send(event);
    event = {};
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.which = 1;
    event.motion.state = SDL_BUTTON_LMASK;
    event.motion.x = 700;
    event.motion.y = 500;
    send(event);
    harness.AdvanceMillis(3000);
    EXPECT_FALSE(std::holds_alternative<umbra::ui::chrome::Hidden>(
        harness.Driver().State().chrome));
    event = {};
    event.type = SDL_EVENT_MOUSE_BUTTON_UP;
    event.button.which = 1;
    event.button.button = SDL_BUTTON_LEFT;
    event.button.x = 700;
    event.button.y = 500;
    send(event);
    harness.AdvanceMillis(499);
    EXPECT_FALSE(std::holds_alternative<umbra::ui::chrome::Hidden>(
        harness.Driver().State().chrome));
    harness.AdvanceMillis(1);
    EXPECT_TRUE(std::holds_alternative<umbra::ui::chrome::Hidden>(
        harness.Driver().State().chrome));
  }
}

TEST(CursorVisibilityTest, FollowsChromeAndRestoresOnMouseFocusAndClose) {
  std::vector<bool> changes;
  {
    CursorVisibility cursor(
        [](void* context, bool visible) {
          static_cast<std::vector<bool>*>(context)->push_back(visible);
          return true;
        },
        &changes);
    SDL_Event event{};
    event.type = SDL_EVENT_WINDOW_MOUSE_ENTER;
    cursor.HandleEvent(event);
    cursor.Frame(true, false);
    cursor.Frame(false, false);
    EXPECT_EQ(changes, (std::vector<bool>{false}));
    cursor.Frame(true, false);
    EXPECT_EQ(changes, (std::vector<bool>{false}));
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.which = 1;
    cursor.HandleEvent(event);
    EXPECT_EQ(changes, (std::vector<bool>{false, true}));
    cursor.Frame(false, false);
    event.type = SDL_EVENT_WINDOW_MOUSE_LEAVE;
    cursor.HandleEvent(event);
    EXPECT_EQ(changes, (std::vector<bool>{false, true, false, true}));
    cursor.Frame(true, false);
    cursor.Frame(false, false);
    EXPECT_EQ(changes.size(), 4U);
    event.type = SDL_EVENT_WINDOW_MOUSE_ENTER;
    cursor.HandleEvent(event);
    cursor.Frame(false, false);
    event.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    cursor.HandleEvent(event);
    EXPECT_EQ(changes,
              (std::vector<bool>{false, true, false, true, false, true}));
    cursor.Frame(false, false);
    EXPECT_EQ(changes.size(), 6U);
    event.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
    cursor.HandleEvent(event);
    cursor.Frame(true, false);
    cursor.Frame(false, false);
    cursor.Frame(false, true);
    EXPECT_EQ(changes.size(), 8U);
    cursor.Frame(true, false);
    cursor.Frame(false, false);
  }
  EXPECT_EQ(changes.size(), 10U);
  EXPECT_TRUE(changes.back());
}

TEST(CursorVisibilityTest, RetriesFailedRestoreOnCloseAndHideOnNextCycle) {
  std::vector<bool> changes;
  {
    CursorVisibility cursor(
        [](void* context, bool visible) {
          auto& values = *static_cast<std::vector<bool>*>(context);
          values.push_back(visible);
          return values.size() != 1 && values.size() != 3;
        },
        &changes);
    SDL_Event event{};
    event.type = SDL_EVENT_WINDOW_MOUSE_ENTER;
    cursor.HandleEvent(event);
    cursor.Frame(false, false);
    cursor.Frame(false, false);
    EXPECT_EQ(changes.size(), 1U);
    cursor.Frame(true, false);
    cursor.Frame(false, false);
    event.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    cursor.HandleEvent(event);
    EXPECT_EQ(changes, (std::vector<bool>{false, false, true}));
  }
  EXPECT_EQ(changes, (std::vector<bool>{false, false, true, true}));
}

TEST(InputTranslatorTest, VolumePopoverFollowsMouseHoverWithDelayedDismissal) {
  Layout layout = LayoutWithVolumeButton();
  InputTranslator translator;
  SDL_Event motion{};
  motion.type = SDL_EVENT_MOUSE_MOTION;
  motion.motion.which = 1;
  motion.motion.x = 220;
  motion.motion.y = 320;
  const auto move = [&](std::int64_t now_us) {
    static_cast<void>(translator.Translate(motion, layout, true, false, {},
                                           false, false, now_us));
  };
  move(1'000);
  EXPECT_FALSE(translator.VolumeOpen());
  EXPECT_FALSE(translator.ExpireVolume(80'999));
  EXPECT_TRUE(translator.ExpireVolume(81'000));
  EXPECT_TRUE(translator.VolumeOpen());
  layout.volume_hover = Rect{200, 160, 40, 180};
  motion.motion.y = 295;
  move(82'000);
  EXPECT_TRUE(translator.VolumeOpen());
  motion.motion.x = 300;
  move(83'000);
  EXPECT_FALSE(translator.ExpireVolume(302'999));
  EXPECT_TRUE(translator.VolumeOpen());
  motion.motion.x = 220;
  move(302'999);
  EXPECT_FALSE(translator.ExpireVolume(303'000));
  EXPECT_TRUE(translator.VolumeOpen());

  motion.motion.x = 300;
  move(304'000);
  motion.motion.x = 310;
  move(380'000);
  EXPECT_FALSE(translator.ExpireVolume(523'999));
  EXPECT_TRUE(translator.ExpireVolume(524'000));
  EXPECT_FALSE(translator.VolumeOpen());

  motion.motion.x = 220;
  move(525'000);
  ASSERT_TRUE(translator.ExpireVolume(605'000));
  ASSERT_TRUE(translator.VolumeOpen());
  SDL_Event leave{};
  leave.type = SDL_EVENT_WINDOW_MOUSE_LEAVE;
  static_cast<void>(translator.Translate(leave, layout, true, false, {}, false,
                                         false, 606'000));
  EXPECT_FALSE(translator.ExpireVolume(905'999));
  EXPECT_TRUE(translator.ExpireVolume(906'000));
  EXPECT_FALSE(translator.VolumeOpen());
}

TEST(InputTranslatorTest, VolumeRestsLongerBeforeOpeningInTheRightGroup) {
  Layout layout = LayoutWithVolumeButton();
  layout.volume_right_group = true;
  InputTranslator translator;
  SDL_Event motion{};
  motion.type = SDL_EVENT_MOUSE_MOTION;
  motion.motion.which = 1;
  motion.motion.x = 220;
  motion.motion.y = 320;
  static_cast<void>(translator.Translate(motion, layout, true, false, {}, false,
                                         false, 1'000));
  EXPECT_FALSE(translator.ExpireVolume(120'999));
  EXPECT_TRUE(translator.ExpireVolume(121'000));
  EXPECT_TRUE(translator.VolumeOpen());
}

TEST(InputTranslatorTest, VolumeRevealedByAKeyClosesAfterItsTimeout) {
  InputTranslator translator;
  translator.RevealVolume(1'000);
  EXPECT_TRUE(translator.VolumeOpen());
  EXPECT_FALSE(translator.ExpireVolume(1'200'999));
  translator.RevealVolume(1'200'999);
  EXPECT_FALSE(translator.ExpireVolume(2'400'998));
  EXPECT_TRUE(translator.ExpireVolume(2'400'999));
  EXPECT_FALSE(translator.VolumeOpen());
}

TEST(InputTranslatorTest, VolumeHoverClearsSeekTrackProximity) {
  using umbra::ui::ControlId;
  Layout layout = LayoutWithVolumeButton();
  ControlLayout seek;
  seek.id = ControlId::kSeekBar;
  seek.hit = Rect{0, 244, 640, 44};
  seek.track = Rect{0, 264, 640, 4};
  layout.controls.push_back(seek);
  InputTranslator translator;
  SDL_Event motion{};
  motion.type = SDL_EVENT_MOUSE_MOTION;
  motion.motion.x = 120;
  motion.motion.y = 266;
  EXPECT_TRUE(Contains<umbra::ui::PointerTrackDistance>(
      translator.Translate(motion, layout, true)));

  layout.volume_hover = Rect{200, 160, 40, 180};
  motion.motion.x = 220;
  const auto inputs = translator.Translate(motion, layout, true);
  EXPECT_FALSE(Contains<umbra::ui::PointerTrackDistance>(inputs));
  EXPECT_TRUE(Contains<umbra::ui::PointerLeft>(inputs));
  EXPECT_TRUE(Contains<umbra::ui::PointerEntered>(inputs));
  EXPECT_TRUE(translator.ExpireVolume(80'000));
  EXPECT_TRUE(translator.VolumeOpen());
}

TEST(InputTranslatorTest, FirstVolumeTapOpensAndSecondTapMutes) {
  Layout layout = LayoutWithVolumeButton();
  InputTranslator translator;
  SDL_Event button{};
  button.button.button = SDL_BUTTON_LEFT;
  button.button.which = SDL_TOUCH_MOUSEID;
  button.button.x = 220;
  button.button.y = 320;
  const auto tap = [&] {
    button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    static_cast<void>(translator.Translate(button, layout, true));
    return Release(translator, button, layout, true, {});
  };
  EXPECT_FALSE(Contains<umbra::ui::Activate>(tap()));
  EXPECT_TRUE(translator.VolumeOpen());
  EXPECT_TRUE(Contains<umbra::ui::Activate>(tap()));
  button.button.x = 300;
  static_cast<void>(tap());
  EXPECT_FALSE(translator.VolumeOpen());

  layout.volume_available = false;
  button.button.x = 220;
  EXPECT_TRUE(Contains<umbra::ui::Activate>(tap()));
  EXPECT_FALSE(translator.VolumeOpen());
}

ControlLayout VolumeLine() {
  ControlLayout volume;
  volume.id = umbra::ui::ControlId::kVolume;
  volume.slider = true;
  volume.hit = Rect{243, 300, 116, 40};
  volume.track = Rect{253, 318, 96, 4};
  return volume;
}

SDL_Event PointerAt(SDL_EventType type, float x, Uint32 buttons = 0) {
  SDL_Event event{};
  event.type = type;
  if (type == SDL_EVENT_MOUSE_MOTION) {
    event.motion.which = 1;
    event.motion.state = buttons;
    event.motion.x = x;
    event.motion.y = 320;
  } else {
    event.button.which = 1;
    event.button.button = SDL_BUTTON_LEFT;
    event.button.x = x;
    event.button.y = 320;
  }
  return event;
}

TEST(InputTranslatorTest, PullingFromTheSpeakerSetsTheVolumeAtTheLine) {
  Layout layout = LayoutWithVolumeButton();
  layout.closed_volume = VolumeLine();
  InputTranslator translator;
  const auto send = [&](SDL_EventType type, float x, Uint32 buttons = 0) {
    return translator.Translate(PointerAt(type, x, buttons), layout, true);
  };
  static_cast<void>(send(SDL_EVENT_MOUSE_BUTTON_DOWN, 220));
  EXPECT_FALSE(Contains<umbra::ui::SetVolume>(
      send(SDL_EVENT_MOUSE_MOTION, 226, SDL_BUTTON_LMASK)));
  EXPECT_FALSE(translator.VolumeOpen());
  EXPECT_FALSE(Contains<umbra::ui::SetVolume>(
      send(SDL_EVENT_MOUSE_MOTION, 240, SDL_BUTTON_LMASK)));
  EXPECT_TRUE(translator.VolumeOpen());
  EXPECT_TRUE(Contains<umbra::ui::SetVolume>(
      send(SDL_EVENT_MOUSE_MOTION, 301, SDL_BUTTON_LMASK)));
  EXPECT_FALSE(
      Contains<umbra::ui::Activate>(send(SDL_EVENT_MOUSE_BUTTON_UP, 301)));
}

TEST(InputTranslatorTest, AClickWhereTheSpeakerSlidAwayStillMutes) {
  Layout layout = LayoutWithVolumeButton();
  layout.volume_right_group = true;
  InputTranslator translator;
  const auto send = [&](SDL_EventType type, float x, std::int64_t now_us,
                        Uint32 buttons = 0) {
    return translator.Translate(PointerAt(type, x, buttons), layout, true,
                                false, {}, false, false, now_us);
  };
  static_cast<void>(send(SDL_EVENT_MOUSE_MOTION, 220, 1'000));
  ASSERT_TRUE(translator.ExpireVolume(121'000));
  ControlLayout volume = VolumeLine();
  volume.hit = Rect{143, 300, 116, 40};
  volume.track = Rect{153, 318, 96, 4};
  layout.controls = {volume};

  static_cast<void>(send(SDL_EVENT_MOUSE_BUTTON_DOWN, 220, 130'000));
  EXPECT_FALSE(Contains<umbra::ui::SetVolume>(
      send(SDL_EVENT_MOUSE_MOTION, 224, 140'000, SDL_BUTTON_LMASK)));
  const auto muted = send(SDL_EVENT_MOUSE_BUTTON_UP, 224, 150'000);
  EXPECT_TRUE(Contains<umbra::ui::Activate>(muted));
  EXPECT_FALSE(Contains<umbra::ui::SetVolume>(muted));

  static_cast<void>(send(SDL_EVENT_MOUSE_BUTTON_DOWN, 220, 160'000));
  EXPECT_TRUE(Contains<umbra::ui::SetVolume>(
      send(SDL_EVENT_MOUSE_MOTION, 226, 170'000, SDL_BUTTON_LMASK)));
  EXPECT_FALSE(Contains<umbra::ui::Activate>(
      send(SDL_EVENT_MOUSE_BUTTON_UP, 226, 180'000)));
}

TEST(InputTranslatorTest, TouchVolumePopupExpiresAfterItsTapTimeout) {
  const Layout layout = LayoutWithVolumeButton();
  InputTranslator translator;
  SDL_Event button{};
  button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  button.button.button = SDL_BUTTON_LEFT;
  button.button.which = SDL_TOUCH_MOUSEID;
  button.button.x = 220;
  button.button.y = 320;
  static_cast<void>(translator.Translate(button, layout, true));
  button.type = SDL_EVENT_MOUSE_BUTTON_UP;
  EXPECT_TRUE(translator.Translate(button, layout, true).empty());
  SDL_Event released{};
  released.type = SDL_EVENT_FINGER_UP;
  released.tfinger.x = button.button.x / layout.viewport.width;
  released.tfinger.y = button.button.y / layout.viewport.height;
  const auto inputs = translator.Translate(released, layout, true, false, {},
                                           false, false, 1'000);
  EXPECT_FALSE(Contains<umbra::ui::Activate>(inputs));
  ASSERT_TRUE(translator.VolumeOpen());
  EXPECT_FALSE(translator.ExpireVolume(2'600'999));
  EXPECT_TRUE(translator.ExpireVolume(2'601'000));
  EXPECT_FALSE(translator.VolumeOpen());
}

SDL_Event FingerButton(Point point) {
  SDL_Event event{};
  event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  event.button.which = SDL_TOUCH_MOUSEID;
  event.button.button = SDL_BUTTON_LEFT;
  event.button.x = point.x;
  event.button.y = point.y;
  return event;
}

SDL_Event FingerMotion(Point point) {
  SDL_Event event{};
  event.type = SDL_EVENT_MOUSE_MOTION;
  event.motion.which = SDL_TOUCH_MOUSEID;
  event.motion.state = SDL_BUTTON_LMASK;
  event.motion.x = point.x;
  event.motion.y = point.y;
  return event;
}

ControlLayout HitOnly(umbra::ui::ControlId id, Rect hit, Rect track = {}) {
  ControlLayout control;
  control.id = id;
  control.hit = hit;
  control.track = track;
  return control;
}

TEST(InputTranslatorTest, APressBesideTheTouchVolumePopupOnlyClosesIt) {
  using umbra::ui::ControlId;
  Layout layout = LayoutWithVolumeButton();
  layout.controls.push_back(HitOnly(ControlId::kVolume, {200, 190, 40, 90}));
  layout.controls.push_back(
      HitOnly(ControlId::kSeekBar, {20, 285, 600, 46}, {20, 305, 600, 4}));
  layout.controls.push_back(HitOnly(ControlId::kPlayPause, {40, 278, 50, 38}));
  layout.volume_hover = Rect{200, 190, 40, 150};
  for (const Point target :
       {Point{120, 307}, Point{65, 303}, Point{400, 120}}) {
    InputTranslator translator;
    auto speaker = FingerButton({220, 320});
    static_cast<void>(translator.Translate(speaker, layout, true));
    static_cast<void>(Release(translator, speaker, layout, true, {}));
    ASSERT_TRUE(translator.VolumeOpen());

    auto press = FingerButton(target);
    EXPECT_TRUE(translator.Translate(press, layout, true).empty());
    EXPECT_FALSE(translator.VolumeOpen());
    EXPECT_FALSE(translator.Dragging());
    EXPECT_TRUE(
        translator.Translate(FingerMotion(target), layout, true).empty());
    EXPECT_TRUE(Release(translator, press, layout, true, {}).empty());
  }
}

TEST(InputTranslatorTest, VolumeTapStartedBeforeTimeoutStillMutes) {
  const Layout layout = LayoutWithVolumeButton();
  InputTranslator translator;
  SDL_Event button{};
  button.button.button = SDL_BUTTON_LEFT;
  button.button.which = SDL_TOUCH_MOUSEID;
  button.button.x = 220;
  button.button.y = 320;

  button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  static_cast<void>(translator.Translate(button, layout, true));
  EXPECT_FALSE(Contains<umbra::ui::Activate>(
      Release(translator, button, layout, true, {})));

  button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  static_cast<void>(translator.Translate(button, layout, true, false, {}, false,
                                         false, 2'599'999));
  EXPECT_FALSE(translator.ExpireVolume(2'600'000));
  EXPECT_TRUE(Contains<umbra::ui::Activate>(
      Release(translator, button, layout, true, {})));
}

TEST(InputTranslatorTest, HorizontalWheelOpensSidewaysVolumePopover) {
  Layout layout = LayoutWithVolumeButton();
  layout.closed_volume.emplace();
  InputTranslator translator;
  SDL_Event wheel{};
  wheel.type = SDL_EVENT_MOUSE_WHEEL;
  wheel.wheel.mouse_x = 220;
  wheel.wheel.mouse_y = 320;
  wheel.wheel.x = 1;
  wheel.wheel.integer_x = 1;
  EXPECT_TRUE(Contains<umbra::ui::VolumeSteps>(
      translator.Translate(wheel, layout, true)));
  EXPECT_TRUE(translator.VolumeOpen());
}

TEST(InputTranslatorTest, VolumePopoverUsesItsAxisForPointerAndKeyboard) {
  using umbra::ui::ControlId;
  for (const bool vertical : {false, true}) {
    Layout layout;
    layout.viewport = Size{640.0F, 360.0F};
    layout.volume_available = true;
    ControlLayout volume;
    volume.id = ControlId::kVolume;
    volume.slider = true;
    volume.vertical = vertical;
    volume.hit = Rect{100, 100, 104, 104};
    volume.track = vertical ? Rect{150, 102, 4, 100} : Rect{102, 150, 100, 4};
    layout.controls = {volume};
    layout.volume_hover = volume.hit;
    for (const SDL_MouseID device : {SDL_MouseID{1}, SDL_TOUCH_MOUSEID}) {
      InputTranslator translator;
      SDL_Event button{};
      button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
      button.button.button = SDL_BUTTON_LEFT;
      button.button.which = device;
      button.button.x = vertical ? 151.0F : 127.0F;
      button.button.y = vertical ? 177.0F : 151.0F;
      const auto pressed = translator.Translate(button, layout, true);
      ASSERT_FALSE(pressed.empty());
      EXPECT_DOUBLE_EQ(std::get<umbra::ui::SetVolume>(
                           std::get<umbra::ui::Intent>(pressed.back()))
                           .volume,
                       0.25);
      EXPECT_TRUE(translator.Dragging());
      EXPECT_TRUE(translator.VolumeOpen());
      static_cast<void>(Release(translator, button, layout, true, {}));
      EXPECT_FALSE(translator.Dragging());
      if (device == SDL_TOUCH_MOUSEID) {
        EXPECT_FALSE(translator.ExpireVolume(2'199'999));
        EXPECT_TRUE(translator.ExpireVolume(2'200'000));
      }
    }
    InputTranslator translator;
    SDL_Event event{};
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.key = vertical ? SDLK_UP : SDLK_RIGHT;
    const auto keyed =
        translator.Translate(event, layout, true, false, {}, false, true);
    ASSERT_EQ(keyed.size(), 1U);
    EXPECT_EQ(std::get<umbra::ui::VolumeSteps>(
                  std::get<umbra::ui::KeyboardInput>(keyed.front()).intent)
                  .steps,
              1);
    event = {};
    event.type = SDL_EVENT_MOUSE_WHEEL;
    event.wheel.mouse_x = 152;
    event.wheel.mouse_y = 152;
    event.wheel.y = vertical ? 1.0F : 0.0F;
    event.wheel.x = vertical ? 0.0F : 1.0F;
    event.wheel.integer_y = vertical ? 1 : 0;
    event.wheel.integer_x = vertical ? 0 : 1;
    const auto scrolled = translator.Translate(event, layout, true);
    ASSERT_EQ(scrolled.size(), 1U);
    EXPECT_TRUE(Contains<umbra::ui::VolumeSteps>(scrolled));
  }
}

TEST(InputTranslatorTest, CancelledTouchDoesNotCompleteADoubleTap) {
  Layout layout;
  layout.viewport = Size{640.0F, 360.0F};
  const std::vector<std::string> devices{"touch"};
  InputTranslator translator;
  SDL_Event event{};
  event.button.button = SDL_BUTTON_LEFT;
  event.button.which = SDL_TOUCH_MOUSEID;
  event.button.x = 480.0F;
  event.button.y = 30.0F;
  const auto touch = [&](std::uint8_t count, SDL_EventType end) {
    event.button.clicks = count;
    event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    static_cast<void>(
        translator.Translate(event, layout, true, false, devices));
    event.type = SDL_EVENT_MOUSE_BUTTON_UP;
    EXPECT_TRUE(
        translator.Translate(event, layout, true, false, devices).empty());
    SDL_Event released{};
    released.type = end;
    released.tfinger.x = event.button.x / layout.viewport.width;
    released.tfinger.y = event.button.y / layout.viewport.height;
    return translator.Translate(released, layout, true, false, devices);
  };
  EXPECT_TRUE(
      Contains<umbra::ui::ToggleControls>(touch(1, SDL_EVENT_FINGER_UP)));
  EXPECT_TRUE(touch(2, SDL_EVENT_FINGER_CANCELED).empty());
  EXPECT_FALSE(Contains<umbra::ui::SeekSteps>(touch(3, SDL_EVENT_FINGER_UP)));
  EXPECT_TRUE(Contains<umbra::ui::SeekSteps>(touch(4, SDL_EVENT_FINGER_UP)));
}

TEST(InputTranslatorTest, CancelledTouchDoesNotActivateAControlOrSeek) {
  Layout layout;
  layout.viewport = Size{640.0F, 360.0F};
  ControlLayout play;
  play.id = umbra::ui::ControlId::kPlayPause;
  play.hit = Rect{0.0F, 300.0F, 40.0F, 40.0F};
  ControlLayout seek_bar;
  seek_bar.id = umbra::ui::ControlId::kSeekBar;
  seek_bar.hit = Rect{100.0F, 300.0F, 200.0F, 40.0F};
  seek_bar.track = Rect{100.0F, 318.0F, 200.0F, 4.0F};
  seek_bar.slider = true;
  layout.controls = {play, seek_bar};
  const auto cancel = [&](float x) {
    InputTranslator translator;
    SDL_Event event{};
    event.button.button = SDL_BUTTON_LEFT;
    event.button.which = SDL_TOUCH_MOUSEID;
    event.button.x = x;
    event.button.y = 320.0F;
    event.button.clicks = 1;
    event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    static_cast<void>(translator.Translate(event, layout, true));
    event.type = SDL_EVENT_MOUSE_BUTTON_UP;
    EXPECT_TRUE(translator.Translate(event, layout, true).empty());
    event.type = SDL_EVENT_FINGER_CANCELED;
    auto inputs = translator.Translate(event, layout, true);
    EXPECT_FALSE(translator.Dragging());
    EXPECT_EQ(translator.GetInteraction().pressed, std::nullopt);
    event.type = SDL_EVENT_FINGER_UP;
    EXPECT_TRUE(translator.Translate(event, layout, true).empty());
    return inputs;
  };
  EXPECT_TRUE(cancel(20.0F).empty());
  const auto scrubbed = cancel(200.0F);
  EXPECT_TRUE(Contains<umbra::ui::ScrubCancel>(scrubbed));
  EXPECT_FALSE(Contains<umbra::ui::ScrubEnd>(scrubbed));
}

TEST(InputTranslatorTest, RemovingTheMouseEndsOnlyItsOwnScrub) {
  Layout layout;
  ControlLayout seek;
  seek.id = umbra::ui::ControlId::kSeekBar;
  seek.hit = Rect{100.0F, 300.0F, 200.0F, 40.0F};
  seek.track = Rect{100.0F, 318.0F, 200.0F, 4.0F};
  seek.slider = true;
  layout.controls = {seek};

  InputTranslator translator;
  SDL_Event button{};
  button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  button.button.button = SDL_BUTTON_LEFT;
  button.button.which = 1;
  button.button.x = 150.0F;
  button.button.y = 320.0F;
  EXPECT_TRUE(Contains<umbra::ui::ScrubBegin>(
      translator.Translate(button, layout, true)));

  SDL_Event removed{};
  removed.type = SDL_EVENT_MOUSE_REMOVED;
  removed.mdevice.which = 2;
  EXPECT_TRUE(translator.Translate(removed, layout, true).empty());
  EXPECT_TRUE(translator.Dragging());

  removed.mdevice.which = 1;
  EXPECT_TRUE(Contains<umbra::ui::ScrubEnd>(
      translator.Translate(removed, layout, true)));
  EXPECT_FALSE(translator.Dragging());

  button.button.which = 3;
  EXPECT_TRUE(Contains<umbra::ui::ScrubBegin>(
      translator.Translate(button, layout, true)));
}

TEST(StringsTest, PseudoLocalesAccentAndExpandButKeepPlaceholders) {
  const std::string accented = PseudoAccent("Error {code}");
  EXPECT_EQ(accented.front(), '[');
  EXPECT_NE(accented.find("{code}"), std::string::npos);
  EXPECT_NE(accented.find("\xC3\x89"), std::string::npos);
  EXPECT_GT(accented.size(), std::string("Error {code}").size());
  const StringCatalogue mirrored(Locale::kPseudoMirrored);
  EXPECT_EQ(mirrored.Direction(), TextDirection::kRightToLeft);
  EXPECT_EQ(StringCatalogue(Locale::kPseudoAccented).Direction(),
            TextDirection::kLeftToRight);
}

TEST(AnimationTest, EasingStartsAtZeroEndsAtOneAndIsMonotonic) {
  const CubicBezier curve{.x1 = 0.2, .y1 = 0.0, .x2 = 0.0, .y2 = 1.0};
  EXPECT_NEAR(EvaluateEasing(curve, 0.0F), 0.0F, 1e-3);
  EXPECT_NEAR(EvaluateEasing(curve, 1.0F), 1.0F, 1e-3);
  float previous = 0;
  for (int step = 1; step <= 10; ++step) {
    const float value = EvaluateEasing(curve, static_cast<float>(step) / 10);
    EXPECT_GE(value, previous);
    previous = value;
  }
}

TEST(StyleTest, AWidePaletteIsReadAsExtendedSrgb) {
  umbra::theme::Selection selection;
  selection.token_overrides["player.seekbar.played"] =
      R"({"colorSpace":"display-p3","components":[1,0.5,0]})";
  const Style srgb = testing::ThemeStyle(selection);
  for (const float channel :
       {srgb.played.red, srgb.played.green, srgb.played.blue}) {
    EXPECT_GE(channel, 0.0F);
    EXPECT_LE(channel, 1.0F);
  }
  selection.palette = umbra::theme::Palette::kDisplayP3;
  const Style wide = testing::ThemeStyle(selection);
  const umbra::theme::Rgba expected = umbra::theme::ToExtendedSrgb(
      umbra::theme::Rgba{.red = 1, .green = 0.5, .blue = 0, .alpha = 1},
      umbra::theme::Palette::kDisplayP3);
  EXPECT_NEAR(wide.played.red, expected.red, 1e-4);
  EXPECT_NEAR(wide.played.green, expected.green, 1e-4);
  EXPECT_NEAR(wide.played.blue, expected.blue, 1e-4);
  EXPECT_GT(wide.played.red, 1.0F);
  EXPECT_LT(wide.played.blue, 0.0F);
  EXPECT_NEAR(wide.text_primary.red, srgb.text_primary.red, 1e-4);
  EXPECT_NEAR(wide.text_primary.green, srgb.text_primary.green, 1e-4);
  EXPECT_NEAR(wide.text_primary.blue, srgb.text_primary.blue, 1e-4);
  EXPECT_FLOAT_EQ(wide.target, srgb.target);
}

TEST(AnimationTest, ChromeFadeRunsForTheMotionDuration) {
  const Style style = testing::ThemeStyle();
  ChromeFade fade;
  EXPECT_FLOAT_EQ(fade.Advance(true, 0, style), 1.0F);
  EXPECT_FLOAT_EQ(fade.Advance(false, 1000, style), 1.0F);
  const float middle = fade.Advance(false, 1000 + (style.fade_us / 2), style);
  EXPECT_GT(middle, 0.0F);
  EXPECT_LT(middle, 1.0F);
  EXPECT_FALSE(fade.Settled());
  EXPECT_FLOAT_EQ(fade.Advance(false, 1000 + style.fade_us, style), 0.0F);
  EXPECT_TRUE(fade.Settled());
}

TEST(AnimationTest, ASnappedFadeStaysSettledUntilItsGoalChanges) {
  const Style style = testing::ThemeStyle();
  ChromeFade fade;
  EXPECT_FLOAT_EQ(fade.Advance(false, 0, style), 0.0F);
  fade.Snap(true);
  EXPECT_FLOAT_EQ(fade.Advance(true, 0, style), 1.0F);
  EXPECT_TRUE(fade.Settled());
  EXPECT_FLOAT_EQ(fade.Advance(false, 1000, style), 1.0F);
  EXPECT_FALSE(fade.Settled());
}

TEST(AnimationTest, ReducedMotionTurnsFadesAndSpinnersOff) {
  umbra::theme::Selection selection;
  selection.contexts.reduced_motion = true;
  const Style style = testing::ThemeStyle(selection);
  EXPECT_EQ(style.fade_us, 0);
  EXPECT_EQ(style.spinner_period_us, 0);
  ChromeFade fade;
  EXPECT_FLOAT_EQ(fade.Advance(true, 0, style), 1.0F);
  EXPECT_FLOAT_EQ(fade.Advance(false, 1, style), 0.0F);
  EXPECT_FLOAT_EQ(SpinnerPhase(123456, style.spinner_period_us), 0.0F);
}

TEST(MotionTest, TheSettingDecidesUnlessItFollowsThePlatform) {
  using umbra::settings::UiMotionReduce;
  EXPECT_TRUE(ReducesMotion(UiMotionReduce::kAlways, false));
  EXPECT_FALSE(ReducesMotion(UiMotionReduce::kNever, true));
  EXPECT_TRUE(ReducesMotion(UiMotionReduce::kPlatform, true));
  EXPECT_FALSE(ReducesMotion(UiMotionReduce::kPlatform, false));
}

TEST(MotionTest, TheSystemPreferenceIsReadAtMostOncePerInterval) {
  int reads = 0;
  bool reduced = false;
  SystemMotionPreference preference([&] {
    ++reads;
    return reduced;
  });
  EXPECT_FALSE(preference.Reduced(0));
  reduced = true;
  EXPECT_FALSE(preference.Reduced(kSystemMotionRefreshUs - 1));
  EXPECT_EQ(reads, 1);
  EXPECT_TRUE(preference.Reduced(kSystemMotionRefreshUs));
  EXPECT_EQ(reads, 2);
  reduced = false;
  EXPECT_FALSE(preference.Reduced(10));
  EXPECT_EQ(reads, 3);
}

TEST(MotionTest, OnlyThePlatformSettingReportsTheSystemPreference) {
  using umbra::settings::UiMotionReduce;
  testing::DriverHarness harness;
  ReportSystemMotion(harness.Driver(), UiMotionReduce::kAlways, true);
  ReportSystemMotion(harness.Driver(), UiMotionReduce::kNever, true);
  EXPECT_FALSE(harness.Driver().State().system_reduced_motion);
  ReportSystemMotion(harness.Driver(), UiMotionReduce::kPlatform, true);
  EXPECT_TRUE(harness.Driver().State().system_reduced_motion);
  ReportSystemMotion(harness.Driver(), UiMotionReduce::kPlatform, false);
  EXPECT_FALSE(harness.Driver().State().system_reduced_motion);
}

void UseBaseTokenMetrics(Style& style,
                         const umbra::theme::Selection& selection) {
  design_tokens::Context context;
  if (selection.contexts.density == "tablet") {
    context.density = design_tokens::Density::kTablet;
  }
  const design_tokens::Tokens tokens = design_tokens::Resolve(context);
  const auto px = [](design_tokens::Pixels value) {
    return static_cast<float>(value);
  };
  style.tight = px(tokens.lux_token_spacing_stight);
  style.small = px(tokens.lux_token_spacing_ssmall);
  style.medium = px(tokens.lux_token_spacing_smedium);
  style.large = px(tokens.lux_token_spacing_slarge);
  style.extra_large = px(tokens.lux_token_spacing_sextra_ularge);
  style.font_body = px(tokens.lux_token_typography_sfont_usize_sbody);
  style.font_title = px(tokens.lux_token_typography_sfont_usize_stitle);
  style.font_caption = px(tokens.lux_token_typography_sfont_usize_scaption);
}

class LayoutTest : public ::testing::Test {
 protected:
  Layout Compute(void (*scenario)(umbra::ui::Harness&), Size viewport,
                 const umbra::theme::Selection& selection = {},
                 Locale locale = Locale::kEnglish,
                 bool mirror_control_bar = true) {
    umbra::ui::UiConfig config;
    config.rtl = locale == Locale::kPseudoMirrored;
    config.mirror_control_bar = mirror_control_bar;
    config.theme_layout = theme_layout_;
    config.time_mode = time_mode_;
    if (configure_ != nullptr) {
      configure_(config);
    }
    harness_ = std::make_unique<umbra::ui::Harness>(config);
    scenario(*harness_);
    snapshot_ = harness_->Snapshot();
    style_ = testing::ThemeStyle(selection);
    if (restyle_ != nullptr) {
      restyle_(style_, selection);
    }
    if (replay_disc_.has_value()) {
      style_.surfaces["replay-disc"] = *replay_disc_;
    }
    style_.settings_menu = settings_menu_;
    catalogue_ = StringCatalogue(locale);
    return Relayout(viewport);
  }

  [[nodiscard]] Layout Relayout(Size viewport) const {
    LayoutInput input;
    input.viewport = viewport;
    input.view_model = snapshot_.get();
    input.style = &style_;
    input.shaper = &Shaper();
    input.catalogue = &catalogue_;
    input.volume_open = volume_open_;
    input.volume_touch = volume_touch_;
    input.ad_speaker = ad_speaker_;
    input.ad_steps = ad_steps_;
    return ComputeLayout(input);
  }

  std::unique_ptr<umbra::ui::Harness> harness_;
  std::shared_ptr<const umbra::ui::ViewModel> snapshot_;
  std::shared_ptr<const umbra::theme::ThemeLayout> theme_layout_ =
      testing::ExampleLayout("slate", "two_row");
  umbra::ui::TimeMode time_mode_ = umbra::ui::TimeMode::kElapsedTotal;
  std::function<void(umbra::ui::UiConfig&)> configure_;
  std::function<void(Style&, const umbra::theme::Selection&)> restyle_;
  bool volume_open_ = false;
  bool volume_touch_ = false;
  bool ad_speaker_ = false;
  std::optional<int> ad_steps_;
  Style style_;
  std::optional<SurfaceStyle> replay_disc_;
  std::string settings_menu_;
  StringCatalogue catalogue_;
};

TEST_F(LayoutTest, TheNoticeSitsAtTheTopAndSaysWhereTheFileEnds) {
  const Layout layout = Compute(testing::Noticed, Size{960.0F, 540.0F});
  ASSERT_TRUE(layout.notice.has_value());
  EXPECT_EQ(layout.notice->card.x, 16.0F);
  EXPECT_EQ(layout.notice->card.y, 16.0F);
  EXPECT_LE(layout.notice->card.width, 400.0F);
  EXPECT_EQ(layout.notice->message,
            "This video is incomplete. It ends at 10:00.");
  EXPECT_FALSE(layout.notice->close.Empty());
  EXPECT_TRUE(layout.notice->card.Contains(layout.notice->close.Centre()));
}

TEST_F(LayoutTest, TheNoticeLosesItsButtonAndThenItsIconAsThePlayerShrinks) {
  const Layout compact = Compute(testing::Noticed, Size{400.0F, 225.0F});
  ASSERT_TRUE(compact.notice.has_value());
  EXPECT_EQ(compact.notice->card.x, 8.0F);
  EXPECT_EQ(compact.notice->card.width, 384.0F);
  EXPECT_FALSE(compact.notice->close.Empty());
  const Layout narrow = Compute(testing::Noticed, Size{320.0F, 180.0F});
  ASSERT_TRUE(narrow.notice.has_value());
  EXPECT_TRUE(narrow.notice->close.Empty());
  EXPECT_FALSE(narrow.notice->icon.Empty());
  const Layout tiny = Compute(testing::Noticed, Size{220.0F, 124.0F});
  ASSERT_TRUE(tiny.notice.has_value());
  EXPECT_TRUE(tiny.notice->icon.Empty());
}

TEST_F(LayoutTest, AThemeMenuStyleChoosesTheErrorCardOfAWidePlayer) {
  settings_menu_ = "sheet";
  const Layout sheet = Compute(testing::Failed, Size{960.0F, 540.0F});
  ASSERT_TRUE(sheet.error.has_value());
  EXPECT_EQ(sheet.error->style, CardStyle::kSheet);
  EXPECT_EQ(sheet.error->surface.Centre().x, 480.0F);
  EXPECT_EQ(sheet.error->surface_radius, 22.0F);
  EXPECT_TRUE(sheet.error->surface.Contains(sheet.error->icon.Centre()));

  settings_menu_ = "drawer";
  const Layout drawer = Compute(testing::Failed, Size{960.0F, 540.0F});
  ASSERT_TRUE(drawer.error.has_value());
  EXPECT_EQ(drawer.error->surface, (Rect{656.0F, 0.0F, 304.0F, 540.0F}));
  EXPECT_EQ(drawer.error->icon.x, 678.0F);
  EXPECT_EQ(drawer.error->title.front().origin.x, 678.0F);

  settings_menu_ = "list";
  const Layout list = Compute(testing::Failed, Size{960.0F, 540.0F});
  ASSERT_TRUE(list.error.has_value());
  EXPECT_TRUE(list.error->icon.Empty());
  EXPECT_TRUE(list.error->plain_retry);
  const TextBlock& title = list.error->title.front();
  EXPECT_EQ(title.font_size, 24.0F);
  EXPECT_FLOAT_EQ(title.origin.x + (title.shaped.advance * title.font_size),
                  920.0F);
}

TEST_F(LayoutTest, SmallPlayersCentreEveryThemedError) {
  constexpr std::array<std::string_view, 3> kStyles = {"sheet", "drawer",
                                                       "list"};
  for (const std::string_view style : kStyles) {
    SCOPED_TRACE(style);
    settings_menu_ = std::string(style);
    const Layout layout = Compute(testing::Failed, Size{400.0F, 225.0F});
    ASSERT_TRUE(layout.error.has_value());
    EXPECT_EQ(layout.error->style, CardStyle::kPanel);
    EXPECT_TRUE(layout.error->surface.Empty());
    const TextBlock& title = layout.error->title.front();
    EXPECT_NEAR(title.origin.x + (title.shaped.advance * title.font_size / 2),
                200.0F, 0.5F);
  }
}

TEST_F(LayoutTest, AnUprightDrawerThemeShowsTheErrorAsABottomSheet) {
  settings_menu_ = "drawer";
  const Layout layout = Compute(testing::Failed, Size{390.0F, 693.0F});
  ASSERT_TRUE(layout.error.has_value());
  EXPECT_EQ(layout.error->style, CardStyle::kDrawer);
  EXPECT_EQ(layout.error->surface.x, 0.0F);
  EXPECT_EQ(layout.error->surface.width, 390.0F);
  EXPECT_FLOAT_EQ(layout.error->surface.Bottom(), 693.0F);
  EXPECT_EQ(layout.error->title.front().font_size, 18.0F);
}

TEST_F(LayoutTest, AThemeMenuStylePlacesTheNotice) {
  settings_menu_ = "sheet";
  const Layout sheet = Compute(testing::Noticed, Size{960.0F, 540.0F});
  ASSERT_TRUE(sheet.notice.has_value());
  EXPECT_FLOAT_EQ(sheet.notice->card.Centre().x, 480.0F);
  EXPECT_EQ(sheet.notice->card.y, 16.0F);
  EXPECT_EQ(sheet.notice->radius, 16.0F);

  settings_menu_ = "drawer";
  const Layout drawer = Compute(testing::Noticed, Size{960.0F, 540.0F});
  ASSERT_TRUE(drawer.notice.has_value());
  EXPECT_FLOAT_EQ(drawer.notice->card.Right(), 960.0F);
  EXPECT_EQ(drawer.notice->card.y, 20.0F);
  EXPECT_GT(drawer.notice->surface.Right(), 960.0F);

  settings_menu_ = "list";
  const Layout list = Compute(testing::Noticed, Size{960.0F, 540.0F});
  ASSERT_TRUE(list.notice.has_value());
  EXPECT_EQ(list.notice->card.x, 36.0F);
  EXPECT_EQ(list.notice->card.y, 24.0F);
  EXPECT_TRUE(list.notice->icon.Empty());
  EXPECT_EQ(list.notice->lines.front().font_size, 15.0F);
  const Layout upright = Compute(testing::Noticed, Size{390.0F, 693.0F});
  ASSERT_TRUE(upright.notice.has_value());
  EXPECT_EQ(upright.notice->card.x, 18.0F);
  EXPECT_EQ(upright.notice->card.width, 354.0F);
}

TEST_F(LayoutTest, ErrorAndNoticeStylesOverrideTheMenuIndependently) {
  settings_menu_ = "list";
  restyle_ = [](Style& style, const umbra::theme::Selection&) {
    style.error_style = "sheet";
    style.notice_style = "drawer";
  };
  const Layout failed = Compute(testing::Failed, Size{960, 540});
  ASSERT_TRUE(failed.error);
  EXPECT_EQ(failed.error->style, CardStyle::kSheet);
  EXPECT_EQ(failed.error->surface_radius, 22);
  EXPECT_FALSE(failed.error->plain_retry);
  const Layout small = Relayout(Size{400, 225});
  ASSERT_TRUE(small.error);
  EXPECT_EQ(small.error->style, CardStyle::kPanel);

  const Layout noticed = Compute(testing::Noticed, Size{960, 540});
  ASSERT_TRUE(noticed.notice);
  EXPECT_EQ(noticed.notice->style, CardStyle::kDrawer);
  EXPECT_EQ(noticed.notice->card.Right(), 960);
  EXPECT_FALSE(noticed.notice->icon.Empty());
}

TEST_F(LayoutTest, ListNoticesKeepTheDesignInsetsAndTypeAtSmallSizes) {
  struct Case {
    Size viewport;
    Point inset;
    float font_size;
    bool shows_details;
  };
  constexpr std::array<Case, 6> kCases{{
      {.viewport = {600, 338},
       .inset = {36, 24},
       .font_size = 15,
       .shows_details = true},
      {.viewport = {400, 225},
       .inset = {14, 10},
       .font_size = 13,
       .shows_details = true},
      {.viewport = {300, 169},
       .inset = {14, 10},
       .font_size = 11.5F,
       .shows_details = false},
      {.viewport = {200, 113},
       .inset = {14, 10},
       .font_size = 10.5F,
       .shows_details = false},
      {.viewport = {390, 693},
       .inset = {18, 18},
       .font_size = 15,
       .shows_details = true},
      {.viewport = {330, 587},
       .inset = {18, 18},
       .font_size = 15,
       .shows_details = true},
  }};
  settings_menu_ = "list";
  restyle_ = [](Style& style, const umbra::theme::Selection&) {
    style.detailed = true;
  };
  for (const Case& item : kCases) {
    SCOPED_TRACE(item.viewport.width);
    const Layout layout = Compute(testing::Noticed, item.viewport);
    ASSERT_TRUE(layout.notice.has_value());
    const NoticeLayout& notice = *layout.notice;
    EXPECT_EQ(notice.card.x, item.inset.x);
    EXPECT_EQ(notice.card.y, item.inset.y);
    EXPECT_TRUE(notice.icon.Empty());
    ASSERT_FALSE(notice.lines.empty());
    EXPECT_EQ(notice.lines.front().font_size, item.font_size);
    EXPECT_EQ(notice.lines.front().origin.x, item.inset.x);
    EXPECT_EQ(notice.code.has_value(), item.shows_details);
    EXPECT_EQ(notice.close.Empty(), !item.shows_details);
    if (notice.code.has_value()) {
      const TextBlock& line = notice.lines.front();
      if (notice.lines.size() == 1) {
        const float text_end =
            line.origin.x + (line.shaped.advance * line.font_size);
        EXPECT_FLOAT_EQ(notice.code->origin.x, text_end + 9);
      } else {
        EXPECT_FLOAT_EQ(notice.close.Right(), notice.card.Right());
      }
      const float code_end =
          notice.code->origin.x +
          (notice.code->shaped.advance * notice.code->font_size);
      EXPECT_FLOAT_EQ(notice.close.x, code_end + 9);
    }
    if (item.viewport.width < 480) {
      EXPECT_EQ(notice.card.Right(), item.viewport.width - item.inset.x);
    }
  }
  const Layout rtl =
      Compute(testing::Noticed, Size{330, 587}, {}, Locale::kPseudoMirrored);
  ASSERT_TRUE(rtl.notice.has_value());
  ASSERT_GT(rtl.notice->lines.size(), 1U);
  ASSERT_TRUE(rtl.notice->code.has_value());
  EXPECT_FLOAT_EQ(rtl.notice->close.x, rtl.notice->card.x);
  EXPECT_FLOAT_EQ(rtl.notice->code->origin.x, rtl.notice->close.Right() + 9);
}

TEST_F(LayoutTest, ANoticeTakesItsOwnPressesAndItsButtonDismissesIt) {
  const Layout layout = Compute(testing::Noticed, Size{960.0F, 540.0F});
  ASSERT_TRUE(layout.notice.has_value());
  InputTranslator translator;
  const auto click = [&](Point point) {
    SDL_Event event{};
    event.button.button = SDL_BUTTON_LEFT;
    event.button.clicks = 1;
    event.button.x = point.x;
    event.button.y = point.y;
    event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    auto inputs = translator.Translate(event, layout, true, false, {});
    auto released = Release(translator, event, layout, true, {});
    inputs.insert(inputs.end(), released.begin(), released.end());
    return inputs;
  };
  const auto body = click(layout.notice->icon.Centre());
  EXPECT_FALSE(Contains<umbra::ui::DismissNotice>(body));
  EXPECT_FALSE(Contains<umbra::ui::TogglePlay>(body));
  EXPECT_TRUE(
      Contains<umbra::ui::DismissNotice>(click(layout.notice->close.Centre())));
}

TEST_F(LayoutTest, ScreenReadersHearTheNoticeAndCanDismissIt) {
  const Layout layout = Compute(testing::Noticed, Size{960.0F, 540.0F});
  AccessibilityInput input;
  input.view_model = snapshot_.get();
  input.layout = &layout;
  input.catalogue = &catalogue_;
  const AccessibilityTree tree = BuildAccessibilityTree(input);
  const AccessibleNode* status = tree.Find(kAccessibleNoticeId);
  ASSERT_NE(status, nullptr);
  EXPECT_EQ(status->role, AccessibleRole::kStatus);
  EXPECT_EQ(status->name, layout.notice->message);
  const auto intent =
      IntentForAction(tree, kAccessibleNoticeCloseId, AccessibleAction::kPress);
  ASSERT_TRUE(intent.has_value());
  EXPECT_TRUE(std::holds_alternative<umbra::ui::DismissNotice>(*intent));
}

TEST_F(LayoutTest, EveryControlMeetsTheMinimumTargetAndStaysInside) {
  const Layout layout = Compute(testing::Playing, Size{480, 270});
  const auto target = style_.target;
  ASSERT_GE(layout.controls.size(), 4U);
  for (const ControlLayout& control : layout.controls) {
    EXPECT_GE(control.hit.height, target);
    EXPECT_GE(control.hit.x, 0.0F);
    EXPECT_LE(control.hit.Right(), 480.0F);
    EXPECT_LE(control.hit.Bottom(), 270.0F);
    EXPECT_TRUE(layout.band.Intersected(control.hit).width > 0);
  }
}

TEST_F(LayoutTest, KeepsTheLiveBadgeAndRemovesTheClockAndTrackForShortDvr) {
  const auto short_dvr = [](umbra::ui::Harness& harness) {
    harness.Prepare(true);
    harness.Send(umbra::ui::DurationChanged{.duration_us = 0, .live = true});
    harness.Send(
        umbra::ui::SeekableChanged{.start_us = 0, .end_us = 29'999'999});
  };
  const Layout layout = Compute(short_dvr, Size{480, 300});
  EXPECT_EQ(layout.Find(umbra::ui::ControlId::kSeekBar), nullptr);
  EXPECT_FALSE(layout.time_box.has_value());
  EXPECT_FALSE(layout.secondary_time_box.has_value());
  EXPECT_FALSE(layout.live_clock_separator.has_value());
  const auto* live = layout.Find(umbra::ui::ControlId::kLive);
  ASSERT_NE(live, nullptr);
  ASSERT_TRUE(live->label.has_value());
  EXPECT_EQ(live->label->text, "LIVE");
  EXPECT_FLOAT_EQ(live->badge.height, 21.5F);
  EXPECT_FLOAT_EQ(live->icon.width, 7);
  EXPECT_GE(live->hit.height, style_.target);
}

TEST_F(LayoutTest, AClockBesideTheLiveBadgeKeepsTheSeparatorSpacing) {
  using umbra::ui::TimeSeparator;
  for (const auto& [setting, mark] :
       {std::pair{TimeSeparator::kSlash, "/"},
        std::pair{TimeSeparator::kBar, "|"},
        std::pair{TimeSeparator::kDot, "\u00b7"}}) {
    SCOPED_TRACE(mark);
    configure_ = [setting](umbra::ui::UiConfig& config) {
      config.time_separator = setting;
    };
    const Layout layout = Compute(testing::LiveBehind, Size{480, 300});
    const auto* live = layout.Find(umbra::ui::ControlId::kLive);
    ASSERT_NE(live, nullptr);
    ASSERT_TRUE(layout.live_clock_separator.has_value());
    ASSERT_TRUE(layout.time_box.has_value());
    const TextBlock& separator = *layout.live_clock_separator;
    EXPECT_EQ(separator.text, mark);
    EXPECT_NEAR(separator.origin.x - live->hit.Right(), 8, 0.001);
    EXPECT_NEAR(layout.time_box->x - separator.origin.x -
                    (separator.shaped.advance * separator.font_size),
                8, 0.001);
  }
}

TEST_F(LayoutTest, TelevisionPreservesLiveClockSizeAcrossWidths) {
  configure_ = [](umbra::ui::UiConfig& config) {
    config.layout = umbra::ui::Layout::kTv;
    config.control_spacing = umbra::ui::ControlSpacing{};
  };
  restyle_ = [](Style& style, const umbra::theme::Selection&) {
    style.font_body = 21;
  };
  const Layout wide = Compute(testing::LiveBehind, Size{1920, 1080});
  ASSERT_TRUE(wide.time_box.has_value());
  EXPECT_FLOAT_EQ(wide.time_font_size, 14);
  EXPECT_FLOAT_EQ(Relayout(Size{650, 365}).time_font_size, 14);
  EXPECT_FLOAT_EQ(Relayout(Size{600, 338}).time_font_size, 13);
  EXPECT_FLOAT_EQ(Relayout(Size{400, 225}).time_font_size, 12);
}

TEST_F(LayoutTest, HdrPillAppearsAtTheWideBoundaryAndHidesBelowIt) {
  const auto hdr_controls = [](umbra::ui::Harness& harness) {
    testing::Playing(harness);
    umbra::ui::TrackCatalogue tracks;
    tracks.quality = {{.id = "sdr",
                       .label = "",
                       .height = 1080,
                       .bitrate_bps = 5'000'000,
                       .width = 1920,
                       .frame_rate = 30,
                       .codec = umbra::ui::QualityCodec::kUnknown,
                       .range = umbra::ui::QualityRange::kSdr,
                       .playable = true,
                       .current = false},
                      {.id = "hdr",
                       .label = "",
                       .height = 1080,
                       .bitrate_bps = 6'000'000,
                       .width = 1920,
                       .frame_rate = 30,
                       .codec = umbra::ui::QualityCodec::kUnknown,
                       .range = umbra::ui::QualityRange::kPq,
                       .playable = true,
                       .current = true}};
    harness.Send(
        umbra::ui::SetMenu{.root = umbra::ui::BuildPlayerMenu(tracks, "")});
  };
  configure_ = [](umbra::ui::UiConfig& config) { config.detailed_menu = true; };
  const Layout wide = Compute(hdr_controls, Size{620, 360});
  const ControlLayout* hdr = wide.Find(umbra::ui::ControlId::kHdr);
  ASSERT_NE(hdr, nullptr);
  ASSERT_TRUE(hdr->label.has_value());
  EXPECT_EQ(hdr->label->text, "HDR");
  EXPECT_GE(hdr->hit.width, 24.0F);
  EXPECT_GE(hdr->hit.height, 24.0F);
  EXPECT_EQ(Relayout(Size{619, 360}).Find(umbra::ui::ControlId::kHdr), nullptr);
}

TEST_F(LayoutTest, AdControlsDoNotIntersectTheProviderReservedRegion) {
  harness_ = std::make_unique<umbra::ui::Harness>();
  harness_->Prepare(true);
  harness_->Send(
      umbra::ui::AdBreakStarted{.owner = umbra::ui::AdInputOwner::kUi,
                                .skippable = true,
                                .countdown_seconds = 7,
                                .pod_index = 1,
                                .pod_size = 3});
  snapshot_ = harness_->Snapshot();
  style_ = testing::ThemeStyle();
  catalogue_ = StringCatalogue{};
  LayoutInput input;
  input.viewport = Size{480, 270};
  input.view_model = snapshot_.get();
  input.style = &style_;
  input.shaper = &Shaper();
  input.catalogue = &catalogue_;
  const Layout layout = ComputeLayout(input);
  ASSERT_FALSE(layout.provider_reserved.Empty());
  ASSERT_TRUE(layout.ad_position.has_value());
  ASSERT_TRUE(layout.ad_countdown.has_value());
  EXPECT_EQ(layout.ad_position->text, "Ad 1/3");
  EXPECT_EQ(layout.ad_countdown->text, "Skip in 7 seconds");
  for (const ControlLayout& control : layout.controls) {
    EXPECT_FALSE(layout.IntersectsProviderReserved(control.hit));
  }
}

TEST_F(LayoutTest, TheAdTrackSitsBesidePlayAndClearOfTheCreative) {
  for (const std::optional<std::int64_t> duration :
       {std::optional<std::int64_t>(15'000'000),
        std::optional<std::int64_t>()}) {
    harness_ = std::make_unique<umbra::ui::Harness>();
    harness_->Prepare(true);
    harness_->Send(
        umbra::ui::AdBreakStarted{.owner = umbra::ui::AdInputOwner::kUi,
                                  .skippable = false,
                                  .countdown_seconds = 0,
                                  .pod_index = 1,
                                  .pod_size = 1});
    harness_->Send(umbra::ui::AdProgressChanged{.position_us = 3'000'000,
                                                .duration_us = duration});
    snapshot_ = harness_->Snapshot();
    style_ = testing::ThemeStyle();
    catalogue_ = StringCatalogue{};
    LayoutInput input;
    input.viewport = Size{640, 360};
    input.view_model = snapshot_.get();
    input.style = &style_;
    input.shaper = &Shaper();
    input.catalogue = &catalogue_;
    const Layout layout = ComputeLayout(input);
    ASSERT_TRUE(layout.ad_track.has_value());
    EXPECT_EQ(layout.ad_track->clock.width > 0, duration.has_value());
    EXPECT_FALSE(layout.IntersectsProviderReserved(layout.ad_track->track));
    const ControlLayout* play = layout.Find(umbra::ui::ControlId::kPlayPause);
    ASSERT_NE(play, nullptr);
    EXPECT_GE(layout.ad_track->track.x, play->hit.Right());
    for (const ControlLayout& control : layout.controls) {
      const Rect& track = layout.ad_track->track;
      EXPECT_TRUE(
          control.hit.x >= track.Right() || control.hit.Right() <= track.x ||
          control.hit.y >= track.Bottom() || control.hit.Bottom() <= track.y);
    }
  }
}

TEST_F(LayoutTest, LearnMoreIsALabelledBandControlClearOfItsNeighbours) {
  harness_ = std::make_unique<umbra::ui::Harness>();
  harness_->Prepare(true);
  harness_->Send(
      umbra::ui::AdBreakStarted{.owner = umbra::ui::AdInputOwner::kUi,
                                .skippable = true,
                                .countdown_seconds = 7,
                                .pod_index = 1,
                                .pod_size = 3,
                                .click_through = true});
  harness_->Send(umbra::ui::AdSkipAvailable{});
  snapshot_ = harness_->Snapshot();
  style_ = testing::ThemeStyle();
  for (const Locale locale :
       {Locale::kEnglish, Locale::kSpanish, Locale::kCatalan, Locale::kRussian,
        Locale::kPseudoAccented, Locale::kPseudoMirrored}) {
    catalogue_ = StringCatalogue{locale};
    LayoutInput input;
    input.viewport = Size{620, 270};
    input.view_model = snapshot_.get();
    input.style = &style_;
    input.shaper = &Shaper();
    input.catalogue = &catalogue_;
    const Layout layout = ComputeLayout(input);
    const ControlLayout* learn_more =
        layout.Find(umbra::ui::ControlId::kAdLearnMore);
    ASSERT_NE(learn_more, nullptr);
    ASSERT_TRUE(learn_more->label.has_value());
    EXPECT_EQ(learn_more->label->text,
              catalogue_.Resolve("control.ad_learn_more", {}));
    EXPECT_EQ(learn_more->icon_id, IconId::kOpenExternal);
    EXPECT_GE(learn_more->hit.x, layout.band.x);
    EXPECT_LE(learn_more->hit.Right(), layout.band.Right());
    EXPECT_FALSE(layout.IntersectsProviderReserved(learn_more->hit));
    const float label_width =
        learn_more->label->shaped.advance * learn_more->label->font_size;
    EXPECT_GE(learn_more->label->origin.x, learn_more->icon.Right());
    EXPECT_LE(learn_more->label->origin.x + label_width,
              learn_more->hit.Right());
    for (const ControlLayout& other : layout.controls) {
      if (other.id == umbra::ui::ControlId::kAdLearnMore) {
        continue;
      }
      EXPECT_FALSE(learn_more->hit.Intersected(other.hit).width > 0 &&
                   learn_more->hit.Intersected(other.hit).height > 0)
          << static_cast<int>(other.id);
    }
  }
}

void ExpectAdTargetsOutsideProvider(const Layout& layout, float target) {
  EXPECT_FALSE(layout.provider_reserved.Empty());
  EXPECT_FALSE(layout.HitTest(layout.provider_reserved.Centre()));
  for (const ControlLayout& control : layout.controls) {
    EXPECT_FALSE(layout.IntersectsProviderReserved(control.hit));
    EXPECT_GE(control.hit.width, target);
    EXPECT_GE(control.hit.height, target);
    EXPECT_GE(control.hit.x, 0);
    EXPECT_LE(control.hit.Right(), layout.viewport.width);
    EXPECT_LE(control.hit.Bottom(), layout.viewport.height);
    for (const ControlLayout& other : layout.controls) {
      if (&control != &other) {
        EXPECT_TRUE(control.hit.Intersected(other.hit).Empty());
      }
    }
  }
}

TEST_F(LayoutTest, CompactAdFitsItsStatusAndControlsAcrossWidthBoundaries) {
  using umbra::ui::ControlId;
  harness_ = std::make_unique<umbra::ui::Harness>();
  harness_->Prepare(true);
  style_ = testing::ThemeStyle();
  harness_->Send(
      umbra::ui::AdBreakStarted{.owner = umbra::ui::AdInputOwner::kUi,
                                .skippable = true,
                                .countdown_seconds = 7,
                                .pod_index = 1,
                                .pod_size = 3,
                                .click_through = true});
  for (const bool available : {false, true}) {
    if (available) {
      harness_->Send(umbra::ui::AdSkipAvailable{});
    }
    for (const float width : {700.0F, 620.0F, 619.0F, 480.0F, 479.0F, 340.0F,
                              339.0F, 240.0F, 239.0F, 200.0F, 620.0F}) {
      SCOPED_TRACE(width);
      umbra::ui::UiConfig config = harness_->Machine().Config();
      config.viewport_controls = ViewportControlsFor(Size{width, 0}, false);
      harness_->SetConfig(config);
      snapshot_ = harness_->Snapshot();
      const Layout layout = Relayout(Size{width, 270});
      const auto* learn_more = layout.Find(ControlId::kAdLearnMore);
      EXPECT_EQ(learn_more != nullptr, width >= 240.0F);
      if (learn_more != nullptr) {
        EXPECT_EQ(learn_more->icon_id, IconId::kOpenExternal);
        EXPECT_EQ(learn_more->label.has_value(), width >= 620.0F);
      }
      EXPECT_EQ(layout.ad_position.has_value(), width >= 340.0F);
      if (layout.ad_position.has_value()) {
        EXPECT_EQ(layout.ad_position->text,
                  width >= 620.0F ? "Ad 1 of 3" : "Ad 1/3");
      }
      EXPECT_EQ(layout.ad_countdown.has_value(), !available);
      if (layout.ad_countdown.has_value()) {
        EXPECT_EQ(layout.ad_countdown->text,
                  width < 240.0F ? "Skip in 7" : "Skip in 7 seconds");
        EXPECT_FLOAT_EQ(layout.ad_countdown->font_size,
                        width < 480.0F ? 12.0F : style_.font_body);
      }
      for (const ControlId id : {ControlId::kPlayPause, ControlId::kMute,
                                 ControlId::kFullscreen, ControlId::kSkipAd}) {
        ASSERT_NE(layout.Find(id), nullptr) << static_cast<int>(id);
      }
      const auto* volume =
          FindControl(snapshot_->controls.controls, ControlId::kVolume);
      ASSERT_NE(volume, nullptr);
      EXPECT_EQ(volume->focusable, width >= 340.0F);
      EXPECT_EQ(layout.Find(ControlId::kVolume), nullptr);
      EXPECT_EQ(layout.volume_available, width >= 340.0F);
      if (available && width == 239.0F) {
        EXPECT_LT(layout.band.height, 2 * style_.target);
      }
      ExpectAdTargetsOutsideProvider(layout, style_.target);
    }
  }
}

TEST_F(LayoutTest, LearnMoreIsAbsentWithoutAClickThrough) {
  harness_ = std::make_unique<umbra::ui::Harness>();
  harness_->Prepare(true);
  harness_->Send(
      umbra::ui::AdBreakStarted{.owner = umbra::ui::AdInputOwner::kUi});
  snapshot_ = harness_->Snapshot();
  style_ = testing::ThemeStyle();
  catalogue_ = StringCatalogue{};
  LayoutInput input;
  input.viewport = Size{480, 270};
  input.view_model = snapshot_.get();
  input.style = &style_;
  input.shaper = &Shaper();
  input.catalogue = &catalogue_;
  const Layout layout = ComputeLayout(input);
  EXPECT_EQ(layout.Find(umbra::ui::ControlId::kAdLearnMore), nullptr);
}

TEST_F(LayoutTest, AdBandUsesTokenGeometryAcrossFullscreenViewports) {
  harness_ = std::make_unique<umbra::ui::Harness>();
  harness_->Prepare(true);
  harness_->Send(
      umbra::ui::AdBreakStarted{.owner = umbra::ui::AdInputOwner::kUi,
                                .skippable = true,
                                .countdown_seconds = 7,
                                .pod_index = 1,
                                .pod_size = 3});
  snapshot_ = harness_->Snapshot();
  style_ = testing::ThemeStyle();
  catalogue_ = StringCatalogue{};
  LayoutInput input;
  input.viewport = Size{1920, 1080};
  input.view_model = snapshot_.get();
  input.style = &style_;
  input.shaper = &Shaper();
  input.catalogue = &catalogue_;
  const Layout layout = ComputeLayout(input);
  EXPECT_EQ(layout.band.width, input.viewport.width);
  EXPECT_FLOAT_EQ(layout.band.Bottom(), input.viewport.height);
  EXPECT_GT(layout.band.height, 0.0F);
  EXPECT_EQ(layout.provider_reserved.width, input.viewport.width);
  EXPECT_FLOAT_EQ(layout.provider_reserved.Bottom(), layout.band.y);
  ASSERT_TRUE(layout.ad_position.has_value());
  ASSERT_TRUE(layout.ad_countdown.has_value());
  EXPECT_LT(layout.ad_position->origin.x, layout.ad_countdown->origin.x);
  EXPECT_LT(layout.ad_position->origin.y, layout.band.Bottom());
  EXPECT_LT(layout.ad_countdown->origin.y, layout.band.Bottom());
}

TEST_F(LayoutTest, PointerInputInsideTheProviderRegionIsNotForwarded) {
  harness_ = std::make_unique<umbra::ui::Harness>();
  harness_->Prepare(true);
  harness_->Send(
      umbra::ui::AdBreakStarted{.owner = umbra::ui::AdInputOwner::kProvider});
  snapshot_ = harness_->Snapshot();
  style_ = testing::ThemeStyle();
  catalogue_ = StringCatalogue{};
  LayoutInput input;
  input.viewport = Size{480, 270};
  input.view_model = snapshot_.get();
  input.style = &style_;
  input.shaper = &Shaper();
  input.catalogue = &catalogue_;
  const Layout layout = ComputeLayout(input);
  InputTranslator translator;
  SDL_Event event{};
  event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  event.button.button = SDL_BUTTON_LEFT;
  event.button.x = 10;
  event.button.y = 10;
  EXPECT_TRUE(translator.Translate(event, layout, true).empty());
  event.type = SDL_EVENT_MOUSE_BUTTON_UP;
  EXPECT_TRUE(translator.Translate(event, layout, true).empty());

  SDL_Event wheel{};
  wheel.type = SDL_EVENT_MOUSE_WHEEL;
  wheel.wheel.y = -1;
  wheel.wheel.integer_y = -1;
  const Point reserved = layout.provider_reserved.Centre();
  wheel.wheel.mouse_x = reserved.x;
  wheel.wheel.mouse_y = reserved.y;
  EXPECT_TRUE(translator.Translate(wheel, layout, true).empty());

  const Point band = layout.band.Centre();
  wheel.wheel.mouse_x = band.x;
  wheel.wheel.mouse_y = band.y;
  EXPECT_TRUE(translator.Translate(wheel, layout, true).empty());
}

TEST(InputTranslatorTest, EscapeLeavesFullscreenDuringAnAdBreak) {
  umbra::ui::Harness harness;
  harness.Prepare(true);
  harness.Send(umbra::ui::AdBreakStarted{.owner = umbra::ui::AdInputOwner::kUi,
                                         .skippable = true,
                                         .countdown_seconds = 7,
                                         .pod_index = 1,
                                         .pod_size = 3});
  harness.Send(umbra::ui::PresentationChanged{
      .mode = umbra::ui::PresentationMode::kFullscreen});
  harness.ClearEffects();
  InputTranslator translator;
  const Layout layout;
  SDL_Event event{};
  event.type = SDL_EVENT_KEY_DOWN;
  event.key.key = SDLK_ESCAPE;
  const std::vector<umbra::ui::Input> inputs =
      translator.Translate(event, layout, true, true);
  ASSERT_EQ(inputs.size(), 1U);
  ASSERT_TRUE(std::holds_alternative<umbra::ui::Intent>(inputs.front()));
  EXPECT_TRUE(std::holds_alternative<umbra::ui::ToggleFullscreen>(
      std::get<umbra::ui::Intent>(inputs.front())));
  harness.Send(inputs.front());
  std::vector<umbra::ui::RequestPresentation> requests;
  for (const umbra::ui::SequencedEffect& sequenced : harness.Effects()) {
    if (const auto* request =
            std::get_if<umbra::ui::RequestPresentation>(&sequenced.effect)) {
      requests.push_back(*request);
    }
  }
  ASSERT_EQ(requests.size(), 1U);
  EXPECT_EQ(requests.front().mode, umbra::ui::PresentationMode::kInline);
  harness.Send(umbra::ui::PresentationChanged{
      .mode = umbra::ui::PresentationMode::kInline});
  EXPECT_TRUE(harness.Snapshot()->modes.ad_active);
}

class ScrollScrubTest : public LayoutTest {
 protected:
  void SetUp() override {
    layout_ = Compute(testing::Playing, Size{480, 270});
    const ControlLayout* seek = layout_.Find(umbra::ui::ControlId::kSeekBar);
    ASSERT_NE(seek, nullptr);
    seek_ = *seek;
  }

  [[nodiscard]] SDL_Event Wheel(
      float x, float y, double fraction, Uint64 time_ms,
      SDL_MouseWheelDirection direction = SDL_MOUSEWHEEL_FLIPPED) const {
    SDL_Event event{};
    event.wheel.type = SDL_EVENT_MOUSE_WHEEL;
    event.wheel.timestamp = time_ms * Uint64{1'000'000};
    event.wheel.x = x / 10.0F;
    event.wheel.y = y / 10.0F;
    event.wheel.direction = direction;
    event.wheel.mouse_x =
        seek_.track.x + (seek_.track.width * static_cast<float>(fraction));
    event.wheel.mouse_y = seek_.track.Centre().y;
    return event;
  }

  std::vector<umbra::ui::Intent> Send(const SDL_Event& event,
                                      bool chrome_visible = true,
                                      bool seek_scroll_allowed = true,
                                      bool volume_scroll_allowed = true,
                                      double volume = 0.5,
                                      double seek_fraction = 0.25) {
    return Intents(translator_.Translate(
        event, layout_, chrome_visible, false, {}, seek_scroll_allowed, false,
        0, false, volume_scroll_allowed, volume, seek_fraction));
  }

  std::vector<umbra::ui::Intent> End() {
    std::vector<umbra::ui::Input> inputs;
    translator_.EndScroll(inputs);
    return Intents(inputs);
  }

  static std::vector<umbra::ui::Intent> Intents(
      const std::vector<umbra::ui::Input>& inputs) {
    std::vector<umbra::ui::Intent> intents;
    for (const umbra::ui::Input& input : inputs) {
      if (const auto* intent = std::get_if<umbra::ui::Intent>(&input)) {
        intents.push_back(*intent);
      }
    }
    return intents;
  }

  template <typename T>
  static double Fraction(const std::vector<umbra::ui::Intent>& intents,
                         std::size_t index) {
    const T* intent =
        index < intents.size() ? std::get_if<T>(&intents[index]) : nullptr;
    if (intent == nullptr) {
      ADD_FAILURE() << "intent " << index << " is missing or of another kind";
      return -1;
    }
    return intent->fraction;
  }

  template <typename T>
  static bool Only(const std::vector<umbra::ui::Intent>& intents) {
    return intents.size() == 1 && std::holds_alternative<T>(intents.front());
  }

  [[nodiscard]] double Units(double fraction) const {
    return fraction * seek_.track.width;
  }

  Layout layout_;
  ControlLayout seek_;
  InputTranslator translator_;
};

TEST_F(ScrollScrubTest, MacTouchWheelTakesTheLineFromATrackpadAndEndsAtLift) {
  const auto initial = Send(Wheel(-12, 0, 0.25, 100));
  ASSERT_EQ(initial.size(), 2U);
  EXPECT_NEAR(Fraction<umbra::ui::ScrubBegin>(initial, 0), 0.25, 1e-4);
  const float contact = seek_.track.x + seek_.track.width * 0.72F;
  const float delta = seek_.track.width * 0.12F;
  TouchWheel wheel{.position = {contact, seek_.track.y - 24},
                   .motion = {0, 20},
                   .time_ns = 110'000'000,
                   .finger = true,
                   .lift = false,
                   .momentum = false};
  const auto target = translator_.TouchWheelTarget(wheel, layout_, true);
  ASSERT_EQ(target, umbra::ui::ControlId::kSeekBar);
  std::vector<umbra::ui::Input> inputs;
  ASSERT_TRUE(translator_.TranslateTouchWheel(wheel, layout_, target, 110'000,
                                              0.5, inputs));
  ASSERT_EQ(inputs.size(), 2U);
  EXPECT_TRUE(Only<umbra::ui::ScrubEnd>(Intents({inputs.front()})));
  EXPECT_NEAR(Fraction<umbra::ui::ScrubBegin>(Intents(inputs), 1), 0.72, 1e-4);
  EXPECT_TRUE(translator_.UsingTouch());

  inputs.clear();
  wheel.motion = {delta, 2};
  wheel.time_ns += 16'000'000;
  EXPECT_TRUE(translator_.TranslateTouchWheel(wheel, layout_, std::nullopt,
                                              126'000, 0.5, inputs));
  EXPECT_NEAR(Fraction<umbra::ui::ScrubMove>(Intents(inputs), 0), 0.84, 1e-4);

  inputs.clear();
  wheel.time_ns += 16'000'000;
  wheel.momentum = true;
  wheel.motion = {400, 0};
  EXPECT_TRUE(translator_.TranslateTouchWheel(wheel, layout_, std::nullopt,
                                              142'000, 0.5, inputs));
  EXPECT_TRUE(Only<umbra::ui::ScrubEnd>(Intents(inputs)));
  EXPECT_FALSE(translator_.Scrolling());
  EXPECT_FALSE(translator_.TouchKeepsTrackAwake());

  inputs.clear();
  wheel.time_ns += 16'000'000;
  EXPECT_TRUE(translator_.TranslateTouchWheel(wheel, layout_, std::nullopt,
                                              158'000, 0.5, inputs));
  EXPECT_TRUE(inputs.empty());
}

TEST_F(ScrollScrubTest, NativeTrackpadLiftCommitsAndDrainsItsMomentum) {
  ASSERT_FALSE(translator_.Scrolling());
  const auto preview = Send(Wheel(-12, 0, 0.7, 100));
  ASSERT_EQ(preview.size(), 2U);
  EXPECT_NEAR(Fraction<umbra::ui::ScrubBegin>(preview, 0), 0.25, 1e-4);
  TouchWheel wheel{.position = seek_.track.Centre(),
                   .motion = {},
                   .time_ns = 116'000'000,
                   .finger = false,
                   .lift = true,
                   .momentum = false};
  std::vector<umbra::ui::Input> inputs;
  EXPECT_TRUE(translator_.TranslateTouchWheel(wheel, layout_, std::nullopt,
                                              116'000, 0.5, inputs));
  EXPECT_TRUE(Only<umbra::ui::ScrubEnd>(Intents(inputs)));
  EXPECT_FALSE(translator_.Scrolling());
  inputs.clear();
  wheel.lift = false;
  wheel.momentum = true;
  wheel.motion = {150, 0};
  wheel.time_ns += 16'000'000;
  EXPECT_TRUE(translator_.TranslateTouchWheel(wheel, layout_, std::nullopt,
                                              132'000, 0.5, inputs));
  EXPECT_TRUE(inputs.empty());
}

TEST_F(ScrollScrubTest,
       MacTouchWheelReanchorsOnTheContactAndMirrorsRightToLeft) {
  for (auto& control : layout_.controls) {
    if (control.id == umbra::ui::ControlId::kSeekBar) control.rtl = true;
  }
  TouchWheel wheel{.position = {seek_.track.x + seek_.track.width * 0.3F,
                                seek_.track.Centre().y},
                   .motion = {},
                   .time_ns = 200'000'000,
                   .finger = true,
                   .lift = false,
                   .momentum = false};
  std::vector<umbra::ui::Input> inputs;
  ASSERT_TRUE(translator_.TranslateTouchWheel(
      wheel, layout_, translator_.TouchWheelTarget(wheel, layout_, true),
      200'000, 0.5, inputs));
  EXPECT_NEAR(Fraction<umbra::ui::ScrubBegin>(Intents(inputs), 0), 0.7, 1e-4);
  inputs.clear();
  wheel.time_ns += 16'000'000;
  wheel.position.x = seek_.track.x + seek_.track.width * 0.9F;
  wheel.motion.x = 200;
  EXPECT_TRUE(translator_.TranslateTouchWheel(wheel, layout_, std::nullopt,
                                              216'000, 0.5, inputs));
  EXPECT_NEAR(Fraction<umbra::ui::ScrubMove>(Intents(inputs), 0), 0.1, 1e-4);
}

TEST_F(ScrollScrubTest, WheelSeekingIsOffByDefault) {
  const auto across = static_cast<float>(-Units(0.1));
  EXPECT_TRUE(translator_.Translate(Wheel(across, 0, 0.25, 100), layout_, true)
                  .empty());
  EXPECT_TRUE(Send(Wheel(across, 0.2F, 0.25, 116), true, false).empty());
  EXPECT_FALSE(translator_.Scrolling());
}

TEST_F(ScrollScrubTest, MacTouchWheelKeepsItsFirstContactWhenTheTrackGrows) {
  const Rect track = seek_.track;
  TouchWheel wheel{
      .position = {track.x + track.width * 0.35F, track.Centre().y},
      .motion = {-track.width * 0.5F, 0},
      .time_ns = 200'000'000,
      .finger = true,
      .lift = false,
      .momentum = false};
  std::vector<umbra::ui::Input> inputs;
  ASSERT_TRUE(translator_.TranslateTouchWheel(
      wheel, layout_, translator_.TouchWheelTarget(wheel, layout_, true),
      200'000, 0.5, inputs));
  EXPECT_EQ(Fraction<umbra::ui::ScrubMove>(Intents(inputs), 1), 0.0);

  auto line = std::ranges::find(
      layout_.controls, umbra::ui::ControlId::kSeekBar, &ControlLayout::id);
  ASSERT_NE(line, layout_.controls.end());
  line->track.x -= track.width * 0.25F;
  line->track.width += track.width * 0.25F;
  const auto fitted = translator_.TouchSeekFraction(layout_);
  ASSERT_TRUE(fitted.has_value());
  EXPECT_NEAR(*fitted, 0.08, 1e-4);
}

TEST_F(ScrollScrubTest, DisablingWheelSeekingCommitsTheCurrentScrub) {
  const auto across = static_cast<float>(-Units(0.1));
  ASSERT_EQ(Send(Wheel(across, 0, 0.25, 100)).size(), 2U);
  EXPECT_TRUE(Only<umbra::ui::ScrubEnd>(
      Send(Wheel(across, 0, 0.25, 116), true, false)));
  EXPECT_TRUE(Send(Wheel(across, 0, 0.25, 132), true, false).empty());
  EXPECT_FALSE(translator_.Scrolling());
}

TEST_F(ScrollScrubTest, TheSettingDoesNotAffectAnSdlTouchDrag) {
  const Point start = seek_.track.Centre();
  const float end = start.x + (seek_.track.width / 4);
  for (const bool enabled : {false, true}) {
    SDL_Event press{};
    press.button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    press.button.button = SDL_BUTTON_LEFT;
    press.button.which = SDL_TOUCH_MOUSEID;
    press.button.x = start.x;
    press.button.y = start.y;
    EXPECT_TRUE(Only<umbra::ui::ScrubBegin>(Send(press, true, enabled)));

    SDL_Event motion{};
    motion.motion.type = SDL_EVENT_MOUSE_MOTION;
    motion.motion.which = SDL_TOUCH_MOUSEID;
    motion.motion.x = end;
    motion.motion.y = start.y;
    const auto moved = Send(motion, true, enabled);
    ASSERT_TRUE(Only<umbra::ui::ScrubMove>(moved));
    EXPECT_NEAR(Fraction<umbra::ui::ScrubMove>(moved, 0), 0.75, 1e-4);

    press.button.type = SDL_EVENT_MOUSE_BUTTON_UP;
    EXPECT_TRUE(Send(press, true, enabled).empty());
    SDL_Event release{};
    release.tfinger.type = SDL_EVENT_FINGER_UP;
    release.tfinger.x = 1;
    release.tfinger.y = start.y / layout_.viewport.height;
    EXPECT_TRUE(Only<umbra::ui::ScrubEnd>(Send(release, true, enabled)));
  }
}

TEST_F(ScrollScrubTest, AHorizontalScrollOnTheSeekBarScrubsFromThePointer) {
  const auto step = static_cast<float>(-Units(0.1));
  const auto begin = Send(Wheel(step, 0.1F, 0.25, 100));
  ASSERT_EQ(begin.size(), 2U);
  EXPECT_NEAR(Fraction<umbra::ui::ScrubBegin>(begin, 0), 0.25, 1e-4);
  EXPECT_NEAR(Fraction<umbra::ui::ScrubMove>(begin, 1), 0.35, 1e-4);
  const auto move = Send(Wheel(step, -0.2F, 0.25, 116));
  ASSERT_EQ(move.size(), 1U);
  EXPECT_NEAR(Fraction<umbra::ui::ScrubMove>(move, 0), 0.45, 1e-4);
  EXPECT_TRUE(translator_.Scrolling());
  EXPECT_TRUE(Only<umbra::ui::ScrubEnd>(End()));
  EXPECT_FALSE(translator_.Scrolling());
  EXPECT_TRUE(End().empty());
}

TEST_F(ScrollScrubTest,
       TrackpadSeekStartsAtThePlayheadAndMovesTenPointsPerUnit) {
  const double playhead = 0.5;
  for (int index = 0; index < 3; ++index) {
    SDL_Event event = Wheel(-1, 0, 0.25, 100 + (index * 16));
    event.wheel.integer_x = 1;
    const auto inputs = Send(event, true, true, true, 0.5, playhead);
    if (index < 2) {
      EXPECT_TRUE(inputs.empty());
      continue;
    }
    ASSERT_EQ(inputs.size(), 2U);
    EXPECT_NEAR(Fraction<umbra::ui::ScrubBegin>(inputs, 0), playhead, 1e-4);
    EXPECT_NEAR(Fraction<umbra::ui::ScrubMove>(inputs, 1),
                playhead + (3.0 / seek_.track.width), 1e-4);
  }
}

TEST_F(ScrollScrubTest, AnUninvertedScrollMovesTheOtherWayAndStopsAtTheEnds) {
  const auto begin = Send(
      Wheel(static_cast<float>(Units(0.2)), 0, 0.5, 100, SDL_MOUSEWHEEL_NORMAL),
      true, true, true, 0.5, 0.5);
  EXPECT_NEAR(Fraction<umbra::ui::ScrubMove>(begin, 1), 0.7, 1e-4);
  const auto past = Send(
      Wheel(static_cast<float>(Units(2)), 0, 0.5, 116, SDL_MOUSEWHEEL_NORMAL),
      true, true, true, 0.5, 0.5);
  EXPECT_NEAR(Fraction<umbra::ui::ScrubMove>(past, 0), 1.0, 1e-4);
  const auto back = Send(Wheel(static_cast<float>(-Units(0.1)), 0, 0.5, 132,
                               SDL_MOUSEWHEEL_NORMAL),
                         true, true, true, 0.5, 0.5);
  EXPECT_NEAR(Fraction<umbra::ui::ScrubMove>(back, 0), 0.9, 1e-4);
}

TEST_F(ScrollScrubTest, AJitterTooSmallToBeADragDoesNotSeek) {
  EXPECT_TRUE(Send(Wheel(-0.1F, 0, 0.25, 100)).empty());
  EXPECT_FALSE(translator_.Scrolling());
  EXPECT_TRUE(End().empty());
}

TEST_F(ScrollScrubTest, APauseStartsANewScrub) {
  const auto step = static_cast<float>(-Units(0.1));
  ASSERT_EQ(Send(Wheel(step, 0, 0.25, 100)).size(), 2U);
  const auto later = Send(Wheel(step, 0, 0.6, 600), true, true, true, 0.5, 0.6);
  ASSERT_EQ(later.size(), 3U);
  EXPECT_TRUE(std::holds_alternative<umbra::ui::ScrubEnd>(later[0]));
  EXPECT_NEAR(Fraction<umbra::ui::ScrubBegin>(later, 1), 0.6, 1e-4);
}

TEST_F(ScrollScrubTest, AnotherMouseStartsItsOwnScrub) {
  const auto step = static_cast<float>(-Units(0.1));
  SDL_Event first = Wheel(step, 0, 0.25, 100);
  first.wheel.which = 1;
  ASSERT_EQ(Send(first).size(), 2U);
  SDL_Event second = Wheel(step, 0, 0.6, 116);
  second.wheel.which = 2;
  const auto inputs = Send(second, true, true, true, 0.5, 0.6);
  ASSERT_EQ(inputs.size(), 3U);
  EXPECT_TRUE(std::holds_alternative<umbra::ui::ScrubEnd>(inputs[0]));
  EXPECT_NEAR(Fraction<umbra::ui::ScrubBegin>(inputs, 1), 0.6, 1e-4);
}

TEST_F(ScrollScrubTest, AVerticalScrollOnTheSeekLineScrubsFromThePointer) {
  const auto begin = Send(Wheel(0, static_cast<float>(-Units(0.1)), 0.25, 100));
  ASSERT_EQ(begin.size(), 2U);
  EXPECT_NEAR(Fraction<umbra::ui::ScrubBegin>(begin, 0), 0.25, 1e-4);
  EXPECT_NEAR(Fraction<umbra::ui::ScrubMove>(begin, 1), 0.35, 1e-4);
  EXPECT_TRUE(Only<umbra::ui::ScrubEnd>(End()));
}

TEST_F(ScrollScrubTest, SeekWheelTargetExtendsFourteenPixelsFromTheLine) {
  const auto step = static_cast<float>(-Units(0.1));
  SDL_Event outside = Wheel(step, 0, 0.25, 100);
  outside.wheel.mouse_y = seek_.track.Centre().y + 14.1F;
  EXPECT_TRUE(Send(outside).empty());
  SDL_Event inside = Wheel(step, 0, 0.25, 116);
  inside.wheel.mouse_y = seek_.track.Centre().y + 13.9F;
  const auto inputs = Send(inside);
  ASSERT_EQ(inputs.size(), 2U);
  EXPECT_NEAR(Fraction<umbra::ui::ScrubMove>(inputs, 1), 0.35, 1e-4);
}

TEST_F(ScrollScrubTest, ASlightVerticalStartOnTheBarLeavesTheVolumeAlone) {
  EXPECT_TRUE(Send(Wheel(0, 0.2F, 0.25, 100)).empty());
  const auto horizontal =
      Send(Wheel(static_cast<float>(-Units(0.1)), 0, 0.25, 116));
  ASSERT_EQ(horizontal.size(), 2U);
  EXPECT_NEAR(Fraction<umbra::ui::ScrubMove>(horizontal, 1), 0.35, 1e-4);
}

TEST_F(ScrollScrubTest, SeekChoosesItsAxisFromAccumulatedTravel) {
  EXPECT_TRUE(Send(Wheel(-1.1F, -1.2F, 0.25, 100)).empty());
  EXPECT_TRUE(Send(Wheel(-2.3F, -1.9F, 0.25, 116)).empty());
  const auto inputs = Send(Wheel(-1.0F, 0, 0.25, 132));
  ASSERT_EQ(inputs.size(), 2U);
  EXPECT_NEAR(Fraction<umbra::ui::ScrubMove>(inputs, 1),
              0.25 + (3.3 / seek_.track.width), 1e-4);
}

TEST_F(ScrollScrubTest,
       VolumeWheelUsesStepsForTicksAndContinuousMotionForTrackpads) {
  const ControlLayout* mute = layout_.Find(umbra::ui::ControlId::kMute);
  const ControlLayout* volume = layout_.Find(umbra::ui::ControlId::kVolume);
  if (volume == nullptr && layout_.closed_volume.has_value()) {
    volume = &*layout_.closed_volume;
  }
  ASSERT_NE(mute, nullptr);
  ASSERT_NE(volume, nullptr);
  const Point point = mute->hit.Centre();
  const double slider_range =
      volume->vertical ? volume->track.height : volume->track.width;
  ASSERT_GT(slider_range, 0);
  for (const int ticks : {-1, 1}) {
    const Uint64 timestamp = ticks < 0 ? 100U : 116U;
    SDL_Event tick = Wheel(0, static_cast<float>(ticks * 10), 0.25, timestamp);
    tick.wheel.mouse_x = point.x;
    tick.wheel.mouse_y = point.y;
    tick.wheel.integer_y = ticks;
    const auto steps = Send(tick, true, false);
    ASSERT_TRUE(Only<umbra::ui::VolumeSteps>(steps));
    const auto* volume_steps =
        std::get_if<umbra::ui::VolumeSteps>(&steps.front());
    ASSERT_NE(volume_steps, nullptr);
    EXPECT_EQ(volume_steps->steps, -ticks);
  }

  SDL_Event trackpad = Wheel(0, 1, 0.25, 200);
  trackpad.wheel.mouse_x = point.x;
  trackpad.wheel.mouse_y = point.y;
  trackpad.wheel.integer_y = 1;
  const auto changed = Send(trackpad, true, false);
  ASSERT_TRUE(Only<umbra::ui::SetVolume>(changed));
  const auto* set_volume = std::get_if<umbra::ui::SetVolume>(&changed.front());
  ASSERT_NE(set_volume, nullptr);
  const double vertical_range = volume->vertical ? slider_range : 96.0;
  EXPECT_NEAR(set_volume->volume, 0.5 - (1.0 / vertical_range), 1e-4);
  SDL_Event reversed = Wheel(0, -1, 0.25, 216);
  reversed.wheel.mouse_x = point.x;
  reversed.wheel.mouse_y = point.y;
  const auto restored = Send(reversed, true, false);
  ASSERT_TRUE(Only<umbra::ui::SetVolume>(restored));
  EXPECT_NEAR(std::get<umbra::ui::SetVolume>(restored.front()).volume, 0.5,
              1e-4);
  SDL_Event sideways = Wheel(1, 0, 0.25, 232);
  sideways.wheel.mouse_x = point.x;
  sideways.wheel.mouse_y = point.y;
  const auto horizontal = Send(sideways, true, false);
  ASSERT_TRUE(Only<umbra::ui::SetVolume>(horizontal));
  const double horizontal_range = volume->vertical ? 96.0 : slider_range;
  EXPECT_NEAR(std::get<umbra::ui::SetVolume>(horizontal.front()).volume,
              0.5 - (1.0 / horizontal_range), 1e-4);
  SDL_Event disabled = Wheel(0, 1, 0.25, 248);
  disabled.wheel.mouse_x = point.x;
  disabled.wheel.mouse_y = point.y;
  EXPECT_TRUE(Send(disabled, true, false, false).empty());
}

TEST_F(ScrollScrubTest, GlideAfterLiftDoesNotContinueSeekingOrChangingVolume) {
  const float seek_delta = -6.0F;
  const auto seek_start = Send(Wheel(seek_delta, 0, 0.25, 100));
  ASSERT_EQ(seek_start.size(), 2U);
  double seek_at_lift = Fraction<umbra::ui::ScrubMove>(seek_start, 1);
  for (int index = 1; index <= 4; ++index) {
    const auto moved = Send(Wheel(seek_delta, 0, 0.25, 100 + (index * 16)));
    ASSERT_TRUE(Only<umbra::ui::ScrubMove>(moved));
    seek_at_lift = Fraction<umbra::ui::ScrubMove>(moved, 0);
  }
  double seek_after_glide = -1;
  float seek_tail = seek_delta;
  for (int index = 1; index <= 10; ++index) {
    seek_tail *= 0.89F;
    const auto moved = Send(Wheel(seek_tail, 0, 0.25, 196 + (index * 16)));
    ASSERT_TRUE(Only<umbra::ui::ScrubMove>(moved));
    seek_after_glide = Fraction<umbra::ui::ScrubMove>(moved, 0);
  }
  EXPECT_NEAR(seek_after_glide, seek_at_lift, 1e-4);
  const auto seek_braking = Send(Wheel(seek_tail * 0.65F, 0, 0.25, 372));
  ASSERT_TRUE(Only<umbra::ui::ScrubMove>(seek_braking));
  EXPECT_DOUBLE_EQ(Fraction<umbra::ui::ScrubMove>(seek_braking, 0),
                   seek_at_lift);
  EXPECT_TRUE(Only<umbra::ui::ScrubEnd>(End()));

  const ControlLayout* mute = layout_.Find(umbra::ui::ControlId::kMute);
  ASSERT_NE(mute, nullptr);
  const Point point = mute->hit.Centre();
  const auto volume_wheel = [this, point](float delta, Uint64 time) {
    SDL_Event event = Wheel(0, delta, 0.25, time);
    event.wheel.mouse_x = point.x;
    event.wheel.mouse_y = point.y;
    return Send(event, true, false, true, 0.2);
  };
  const auto volume_start = volume_wheel(-6, 500);
  ASSERT_TRUE(Only<umbra::ui::SetVolume>(volume_start));
  double volume_at_lift =
      std::get<umbra::ui::SetVolume>(volume_start.front()).volume;
  for (int index = 1; index <= 4; ++index) {
    const auto changed = volume_wheel(-6, 500 + (index * 16));
    ASSERT_TRUE(Only<umbra::ui::SetVolume>(changed));
    volume_at_lift = std::get<umbra::ui::SetVolume>(changed.front()).volume;
  }
  double volume_after_glide = -1;
  float volume_tail = -6.0F;
  for (int index = 1; index <= 10; ++index) {
    volume_tail *= 0.89F;
    const auto changed = volume_wheel(volume_tail, 596 + (index * 16));
    ASSERT_TRUE(Only<umbra::ui::SetVolume>(changed));
    volume_after_glide = std::get<umbra::ui::SetVolume>(changed.front()).volume;
  }
  EXPECT_NEAR(volume_after_glide, volume_at_lift, 1e-4);
  const auto volume_braking = volume_wheel(volume_tail * 0.65F, 772);
  ASSERT_TRUE(Only<umbra::ui::SetVolume>(volume_braking));
  EXPECT_DOUBLE_EQ(
      std::get<umbra::ui::SetVolume>(volume_braking.front()).volume,
      volume_at_lift);

  SDL_Event lost{};
  lost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
  static_cast<void>(Send(lost));
  SDL_Event outside = Wheel(0, 6, 0.25, 788);
  outside.wheel.mouse_y = 5;
  EXPECT_TRUE(Send(outside).empty());
}

TEST_F(ScrollScrubTest, SeekWheelTicksUseStepsInBothDirectionsAndAxes) {
  for (const bool vertical : {false, true}) {
    for (const int ticks : {-1, 1}) {
      InputTranslator translator;
      SDL_Event event =
          Wheel(vertical ? 0 : static_cast<float>(ticks * 10),
                vertical ? static_cast<float>(ticks * 10) : 0, 0.4, 100);
      event.wheel.integer_x = vertical ? 0 : ticks;
      event.wheel.integer_y = vertical ? ticks : 0;
      const auto inputs = Intents(translator.Translate(
          event, layout_, true, false, {}, true, false, 0, false, false, 0.5));
      ASSERT_TRUE(Only<umbra::ui::SeekSteps>(inputs));
      const auto* steps = std::get_if<umbra::ui::SeekSteps>(&inputs.front());
      ASSERT_NE(steps, nullptr);
      EXPECT_EQ(steps->steps, -ticks);
    }
  }
}

TEST_F(ScrollScrubTest, FourScrollModesRouteOnlyTheirEnabledLines) {
  for (const bool seek_allowed : {false, true}) {
    for (const bool volume_allowed : {false, true}) {
      InputTranslator translator;
      const auto seek = Intents(translator.Translate(
          Wheel(-static_cast<float>(Units(0.1)), 0, 0.25, 100), layout_, true,
          false, {}, seek_allowed, false, 0, false, volume_allowed, 0.5));
      EXPECT_EQ(seek.size(), seek_allowed ? 2U : 0U);
      if (seek_allowed) {
        EXPECT_TRUE(std::holds_alternative<umbra::ui::ScrubBegin>(seek[0]));
        EXPECT_TRUE(std::holds_alternative<umbra::ui::ScrubMove>(seek[1]));
      }
      std::vector<umbra::ui::Input> ended;
      translator.EndScroll(ended);

      const ControlLayout* mute = layout_.Find(umbra::ui::ControlId::kMute);
      ASSERT_NE(mute, nullptr);
      const Point point = mute->hit.Centre();
      SDL_Event volume_wheel = Wheel(0, 10, 0.25, 200);
      volume_wheel.wheel.mouse_x = point.x;
      volume_wheel.wheel.mouse_y = point.y;
      volume_wheel.wheel.integer_y = 1;
      const auto volume = Intents(translator.Translate(
          volume_wheel, layout_, true, false, {}, seek_allowed, false, 0, false,
          volume_allowed, 0.5));
      if (volume_allowed) {
        ASSERT_TRUE(Only<umbra::ui::VolumeSteps>(volume));
      } else {
        EXPECT_TRUE(volume.empty());
      }
    }
  }
}

TEST_F(ScrollScrubTest, AScrollAwayFromAShownSeekBarDoesNotSeek) {
  const auto across = static_cast<float>(-Units(0.1));
  EXPECT_TRUE(Send(Wheel(across, 0, 0.25, 100), false).empty());
  SDL_Event video = Wheel(across, 0, 0.25, 116);
  video.wheel.mouse_y = 5;
  EXPECT_TRUE(Send(video).empty());
  EXPECT_FALSE(translator_.Scrolling());
}

TEST_F(ScrollScrubTest, APressAKeyAndLosingFocusEndTheScrub) {
  const auto step = static_cast<float>(-Units(0.1));
  ASSERT_EQ(Send(Wheel(step, 0, 0.25, 100)).size(), 2U);
  SDL_Event press{};
  press.button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  press.button.button = SDL_BUTTON_RIGHT;
  EXPECT_TRUE(Only<umbra::ui::ScrubEnd>(Send(press)));

  ASSERT_EQ(Send(Wheel(step, 0, 0.25, 600)).size(), 2U);
  SDL_Event key{};
  key.key.type = SDL_EVENT_KEY_DOWN;
  key.key.key = SDLK_F12;
  EXPECT_TRUE(Only<umbra::ui::ScrubEnd>(Send(key)));

  ASSERT_EQ(Send(Wheel(step, 0, 0.25, 1100)).size(), 2U);
  SDL_Event lost{};
  lost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
  const auto ended = Send(lost);
  ASSERT_FALSE(ended.empty());
  EXPECT_TRUE(std::holds_alternative<umbra::ui::ScrubEnd>(ended.front()));
  EXPECT_FALSE(translator_.Scrolling());
}

TEST_F(LayoutTest, ControlsDoNotOverlap) {
  const Layout layout = Compute(testing::Playing, Size{480, 270});
  for (std::size_t first = 0; first < layout.controls.size(); ++first) {
    for (std::size_t second = first + 1; second < layout.controls.size();
         ++second) {
      const Rect overlap = layout.controls.at(first).hit.Intersected(
          layout.controls.at(second).hit);
      EXPECT_TRUE(overlap.Empty()) << first << " and " << second;
    }
  }
  ASSERT_TRUE(layout.time_box.has_value());
  for (const ControlLayout& control : layout.controls) {
    EXPECT_TRUE(control.hit.Intersected(*layout.time_box).Empty());
  }
}

TEST_F(LayoutTest, LeadingControlsRunLeftToRightAndTrailingSitAtTheRight) {
  const Layout layout = Compute(testing::Playing, Size{480, 270});
  const ControlLayout* play = layout.Find(umbra::ui::ControlId::kPlayPause);
  const ControlLayout* mute = layout.Find(umbra::ui::ControlId::kMute);
  const ControlLayout* fullscreen =
      layout.Find(umbra::ui::ControlId::kFullscreen);
  ASSERT_NE(play, nullptr);
  ASSERT_NE(mute, nullptr);
  ASSERT_NE(fullscreen, nullptr);
  EXPECT_LT(play->hit.x, mute->hit.x);
  EXPECT_GT(fullscreen->hit.x, mute->hit.x);
  EXPECT_LE(fullscreen->hit.Right(), 480.0F);
  const ControlLayout* seek = layout.Find(umbra::ui::ControlId::kSeekBar);
  ASSERT_NE(seek, nullptr);
  EXPECT_LT(seek->hit.Bottom(), play->hit.y + 1.0F);
}

TEST_F(LayoutTest, RightToLeftMirrorsTargetsAndSliderCoordinatesTogether) {
  const Size viewport{480, 270};
  const Layout plain = Compute(testing::Playing, viewport);
  const Layout mirrored =
      Compute(testing::Playing, viewport, {}, Locale::kPseudoMirrored);
  const Layout menus_only =
      Compute(testing::Playing, viewport, {}, Locale::kPseudoMirrored, false);
  for (const ControlLayout& control : plain.controls) {
    const ControlLayout* reversed = mirrored.Find(control.id);
    ASSERT_NE(reversed, nullptr);
    EXPECT_FLOAT_EQ(reversed->hit.x, viewport.width - control.hit.Right());
    EXPECT_EQ(mirrored.HitTest(reversed->hit.Centre()), control.id);
    const ControlLayout* unchanged = menus_only.Find(control.id);
    ASSERT_NE(unchanged, nullptr);
    EXPECT_EQ(control.hit, unchanged->hit);
    if (control.slider) {
      EXPECT_DOUBLE_EQ(SliderFraction(*reversed, reversed->track.x), 1.0);
      EXPECT_DOUBLE_EQ(SliderFraction(*reversed, reversed->track.Right()), 0.0);
      EXPECT_DOUBLE_EQ(SliderFraction(*unchanged, unchanged->track.x), 0.0);
    }
  }
}

TEST(StringsTest, WindowDirectionFollowsThePreferredLanguage) {
  EXPECT_TRUE(IsRightToLeftLanguage("ar"));
  EXPECT_TRUE(IsRightToLeftLanguage("he"));
  EXPECT_TRUE(IsRightToLeftLanguage("he-IL"));
  EXPECT_TRUE(IsRightToLeftLanguage("az-Arab"));
  EXPECT_FALSE(IsRightToLeftLanguage("ar-Latn"));
  EXPECT_FALSE(IsRightToLeftLanguage("en"));
  EXPECT_FALSE(IsRightToLeftLanguage(""));
}

void PlayingWithMenu(umbra::ui::Harness& harness) {
  testing::Playing(harness);
  harness.Send(umbra::ui::SetMenu{.root = umbra::ui::BuildPlayerMenu({}, "")});
}

TEST_F(LayoutTest, ARightGroupVolumeOpensWhereTheSpeakerWas) {
  using umbra::ui::ControlId;
  auto themed = std::make_shared<umbra::theme::ThemeLayout>(*theme_layout_);
  auto& leading = themed->slots.at(0).controls;
  auto& trailing = themed->slots.at(1).controls;
  std::erase(leading, "mute");
  trailing.insert(trailing.begin(), "mute");
  theme_layout_ = std::move(themed);
  for (const auto& [viewport, length] :
       {std::pair{Size{960, 540}, 96.0F}, std::pair{Size{619, 360}, 72.0F},
        std::pair{Size{479, 270}, 58.0F}}) {
    SCOPED_TRACE(viewport.width);
    volume_open_ = false;
    const Layout closed = Compute(PlayingWithMenu, viewport);
    EXPECT_TRUE(closed.volume_available);
    EXPECT_EQ(closed.Find(ControlId::kVolume), nullptr);
    EXPECT_FALSE(closed.volume_hover);

    volume_open_ = true;
    const Layout open = Compute(PlayingWithMenu, viewport);
    const ControlLayout* volume = open.Find(ControlId::kVolume);
    const ControlLayout* mute = open.Find(ControlId::kMute);
    const ControlLayout* was = closed.Find(ControlId::kMute);
    ASSERT_NE(volume, nullptr);
    ASSERT_NE(mute, nullptr);
    ASSERT_NE(was, nullptr);
    ASSERT_TRUE(open.volume_hover);
    EXPECT_TRUE(open.volume_right_group);
    EXPECT_EQ(open.band, closed.band);
    EXPECT_EQ(open.controls.size(), closed.controls.size() + 1);
    EXPECT_FALSE(volume->vertical);
    EXPECT_FLOAT_EQ(volume->track.width, length);
    EXPECT_FLOAT_EQ(volume->track.x, mute->hit.Right() + 13);
    EXPECT_FLOAT_EQ(volume->track.Centre().y, mute->icon.Centre().y);
    EXPECT_FLOAT_EQ(volume->hit.width, length + 20);
    EXPECT_FLOAT_EQ(volume->hit.height, 40);
    EXPECT_FLOAT_EQ(was->hit.x - mute->hit.x, length + 18);
    for (const ControlLayout& control : closed.controls) {
      SCOPED_TRACE(static_cast<int>(control.id));
      ASSERT_NE(open.Find(control.id), nullptr);
      if (control.hit.x >= was->hit.Right()) {
        EXPECT_EQ(open.Find(control.id)->hit, control.hit);
      }
    }
    EXPECT_EQ(open.HitTest(volume->track.Centre()), volume->id);
    EXPECT_TRUE(open.volume_hover->Contains(mute->hit.Centre()));
    EXPECT_DOUBLE_EQ(SliderFraction(*volume, volume->track.Centre()), 0.5);
  }
}

TEST_F(LayoutTest, AnUpwardVolumeStandsAboveTheSpeakerAndReadsFromBottom) {
  using umbra::ui::ControlId;
  configure_ = [](umbra::ui::UiConfig& config) {
    config.volume_direction = umbra::ui::VolumeDirection::kUpwards;
    config.control_glass = umbra::ui::ControlGlass::kInset;
  };
  for (const bool touch : {false, true}) {
    SCOPED_TRACE(touch);
    volume_touch_ = touch;
    volume_open_ = false;
    const Layout closed = Compute(PlayingWithMenu, Size{960, 540});
    volume_open_ = true;
    const Layout open = Compute(PlayingWithMenu, Size{960, 540});
    const ControlLayout* volume = open.Find(ControlId::kVolume);
    const ControlLayout* mute = open.Find(ControlId::kMute);
    ASSERT_NE(volume, nullptr);
    ASSERT_NE(mute, nullptr);
    EXPECT_TRUE(volume->vertical);
    for (const ControlLayout& control : closed.controls) {
      ASSERT_NE(open.Find(control.id), nullptr);
      EXPECT_EQ(open.Find(control.id)->hit, control.hit);
    }
    ASSERT_TRUE(open.volume_body.has_value());
    EXPECT_FLOAT_EQ(open.volume_body->width, touch ? 48.0F : 38.0F);
    EXPECT_FLOAT_EQ(open.volume_body->height, 124);
    EXPECT_FLOAT_EQ(open.volume_body->Centre().x, mute->icon.Centre().x);
    EXPECT_LE(open.volume_body->Bottom(), mute->icon.y);
    EXPECT_FLOAT_EQ(volume->track.height, 96);
    EXPECT_FLOAT_EQ(volume->track.y, open.volume_body->y + 14);
    EXPECT_GE(volume->hit.width, 40);
    EXPECT_DOUBLE_EQ(
        SliderFraction(*volume, Point{volume->track.x, volume->track.Bottom()}),
        0);
    EXPECT_DOUBLE_EQ(
        SliderFraction(*volume, Point{volume->track.x, volume->track.y}), 1);
  }
}

TEST_F(LayoutTest, ASmallPlayerOpensAnUpwardThemesVolumeSideways) {
  configure_ = [](umbra::ui::UiConfig& config) {
    config.volume_direction = umbra::ui::VolumeDirection::kUpwards;
  };
  volume_open_ = true;
  const Layout layout = Compute(PlayingWithMenu, Size{479, 270});
  const ControlLayout* volume = layout.Find(umbra::ui::ControlId::kVolume);
  ASSERT_NE(volume, nullptr);
  EXPECT_FALSE(volume->vertical);
  EXPECT_FLOAT_EQ(volume->track.width, 58);
}

TEST_F(LayoutTest, ASidewaysVolumeLeavesAnEdgeSeekLinePressable) {
  const std::optional<DesktopTheme> theme = testing::CommittedTheme("beam");
  ASSERT_TRUE(theme.has_value());
  theme_layout_ = theme->layout;
  configure_ = [](umbra::ui::UiConfig& config) {
    config.control_spacing = umbra::ui::ControlSpacing{.gap_px = 14,
                                                       .button_gap_px = 22,
                                                       .row_gap_px = 12,
                                                       .side_px = 24,
                                                       .bottom_px = 20};
  };
  volume_open_ = true;
  const Layout layout = Compute(PlayingWithMenu, Size{479, 270});
  const ControlLayout* volume = layout.Find(umbra::ui::ControlId::kVolume);
  ASSERT_NE(volume, nullptr);
  ASSERT_FALSE(volume->vertical);
  const Point middle = volume->track.Centre();
  EXPECT_EQ(layout.HitTest(middle), umbra::ui::ControlId::kVolume);
  for (int above = 1; above <= 18; ++above) {
    const auto above_px = static_cast<float>(above);
    EXPECT_EQ(layout.HitTest({middle.x, 270 - above_px}),
              umbra::ui::ControlId::kSeekBar)
        << above;
  }
}

TEST_F(LayoutTest, EdgeTouchTargetsFollowTheirGlyphsAndWinOverTheSeekLine) {
  using umbra::ui::ControlId;
  configure_ = [](umbra::ui::UiConfig& config) {
    config.control_spacing = umbra::ui::ControlSpacing{.gap_px = 14,
                                                       .button_gap_px = 22,
                                                       .row_gap_px = 12,
                                                       .side_px = 24,
                                                       .bottom_px = 20,
                                                       .captions_px = 66};
    config.progress_style =
        umbra::ui::ProgressStyle{.rest_height_px = 4, .awake_height_px = 7};
  };
  for (const std::string theme_name : {"beam", "laser"}) {
    const std::optional<DesktopTheme> theme =
        testing::CommittedTheme(theme_name);
    ASSERT_TRUE(theme.has_value());
    theme_layout_ = theme->layout;
    for (const Size viewport :
         {Size{960, 540}, Size{600, 338}, Size{400, 225}, Size{390, 693}}) {
      SCOPED_TRACE(::testing::Message() << theme_name << " " << viewport.width
                                        << "x" << viewport.height);
      volume_touch_ = false;
      const Layout mouse = Compute(PlayingWithMenu, viewport);
      volume_touch_ = true;
      const Layout touch = Relayout(viewport);
      const ControlLayout* seek = touch.Find(ControlId::kSeekBar);
      ASSERT_NE(seek, nullptr);
      EXPECT_FLOAT_EQ(seek->hit.height, 50);
      EXPECT_FLOAT_EQ(seek->hit.Bottom(), viewport.height);
      InputTranslator translator;
      const auto press =
          FingerButton({seek->hit.Centre().x, seek->hit.Bottom() - 1});
      EXPECT_TRUE(Contains<umbra::ui::ScrubBegin>(
          translator.Translate(press, mouse, true)));
      EXPECT_TRUE(translator.TouchKeepsTrackAwake());
      float lowest_glyph = 0;
      for (const ControlLayout& button : touch.controls) {
        if (button.region != "bottom" || button.slider || button.icon.Empty()) {
          continue;
        }
        EXPECT_FLOAT_EQ(button.icon.y - button.hit.y, 20);
        EXPECT_FLOAT_EQ(button.hit.Bottom() - button.icon.Bottom(), 3);
        EXPECT_FLOAT_EQ(button.icon.x - button.hit.x, 11);
        EXPECT_FLOAT_EQ(button.hit.Right() - button.icon.Right(), 11);
        lowest_glyph = std::max(lowest_glyph, button.icon.Bottom());
        const ControlLayout* pointed = mouse.Find(button.id);
        if (pointed != nullptr && pointed->region == "bottom") {
          EXPECT_FLOAT_EQ(pointed->icon.y - button.icon.y, 9);
        }
        EXPECT_EQ(
            touch.HitTest({button.icon.Centre().x, button.hit.Bottom() - 1}),
            button.id);
        EXPECT_EQ(
            touch.HitTest({button.icon.Centre().x, seek->hit.Bottom() - 1}),
            ControlId::kSeekBar);
      }
      EXPECT_GE(seek->track.y - lowest_glyph, 15);
      ASSERT_TRUE(touch.captions.has_value());
      ASSERT_TRUE(mouse.captions.has_value());
      EXPECT_FLOAT_EQ(touch.captions->shown - mouse.captions->shown, 9);
      if (touch.time_box) {
        ASSERT_TRUE(touch.time_touch.has_value());
        const Rect clock = *touch.time_box;
        const Rect hit = *touch.time_touch;
        const float height = touch.time_font_size * kTimeLineHeight;
        EXPECT_NEAR(clock.Centre().y - (height / 2) - hit.y, 20, 0.001);
        EXPECT_NEAR(hit.Bottom() - (clock.Centre().y + (height / 2)), 4, 0.001);
        EXPECT_NEAR(clock.x - hit.x, 8, 0.001);
        EXPECT_NEAR(hit.Right() - clock.Right(), 8, 0.001);
        EXPECT_FALSE(touch.HitTest({clock.Centre().x, hit.Bottom() - 1}));
      }
      const Layout live = Compute(testing::LiveBehind, viewport);
      const ControlLayout* badge = live.Find(ControlId::kLive);
      ASSERT_NE(badge, nullptr);
      EXPECT_NEAR(badge->badge.y - badge->hit.y, 20, 0.001);
      EXPECT_NEAR(badge->hit.Bottom() - badge->badge.Bottom(), 6, 0.001);
      EXPECT_NEAR(badge->badge.x - badge->hit.x, 8, 0.001);
      EXPECT_NEAR(badge->hit.Right() - badge->badge.Right(), 8, 0.001);
      EXPECT_EQ(
          live.HitTest({badge->badge.Centre().x, badge->hit.Bottom() - 1}),
          ControlId::kLive);
      ASSERT_TRUE(live.time_box.has_value());
      ASSERT_TRUE(live.time_touch.has_value());
      ASSERT_TRUE(live.live_clock_separator.has_value());
      const Rect clock = *live.time_box;
      const Rect hit = *live.time_touch;
      const float text_height = live.time_font_size * kTimeLineHeight;
      for (const Point point :
           {Point{clock.Centre().x, clock.Centre().y - text_height / 2 - 19},
            Point{clock.Centre().x, clock.Centre().y + text_height / 2 + 3},
            Point{clock.x + 1, clock.Centre().y},
            Point{clock.Right() + 7, clock.Centre().y}}) {
        EXPECT_EQ(live.TouchClockAt(point), TimeSide::kPrimary);
        EXPECT_FALSE(live.HitTest(point));
      }
      EXPECT_LT(badge->hit.Right(), clock.x);
      EXPECT_NEAR(clock.x - hit.x, 8, 0.001);
      EXPECT_NEAR(hit.Right() - clock.Right(), 8, 0.001);
    }
  }
}

TEST(VolumeSliderTest, ShortensInStepsOfFourAndThenGivesUp) {
  EXPECT_FLOAT_EQ(PreferredVolumeLength(960, false), 96);
  EXPECT_FLOAT_EQ(PreferredVolumeLength(960, true), 84);
  EXPECT_FLOAT_EQ(PreferredVolumeLength(619, true), 72);
  EXPECT_FLOAT_EQ(PreferredVolumeLength(479, true), 58);
  EXPECT_FLOAT_EQ(FittedVolumeLength(96, 114), 96);
  EXPECT_FLOAT_EQ(FittedVolumeLength(96, 113), 92);
  EXPECT_FLOAT_EQ(FittedVolumeLength(96, 62), 44);
  EXPECT_FLOAT_EQ(FittedVolumeLength(96, 61), 0);
  EXPECT_FLOAT_EQ(FittedVolumeLength(58, 62), 44);
  EXPECT_FLOAT_EQ(FittedVolumeLength(58, 61), 0);
}

TEST_F(LayoutTest, AnUpwardVolumeInTheTopRegionOpensSideways) {
  auto themed = std::make_shared<umbra::theme::ThemeLayout>(*theme_layout_);
  auto& region = themed->regions.front();
  region.name = "top";
  region.rows.erase(region.rows.begin());
  theme_layout_ = std::move(themed);
  configure_ = [](umbra::ui::UiConfig& config) {
    config.volume_direction = umbra::ui::VolumeDirection::kUpwards;
  };
  volume_open_ = true;
  const Layout layout = Compute(PlayingWithMenu, Size{640, 360});
  const ControlLayout* volume = layout.Find(umbra::ui::ControlId::kVolume);
  ASSERT_NE(volume, nullptr);
  EXPECT_FALSE(volume->vertical);
  EXPECT_GE(volume->hit.y, 0);
  EXPECT_LE(volume->hit.Right(), layout.viewport.width);
}

TEST_F(LayoutTest, TheVolumePopoverStaysHiddenOnTv) {
  volume_open_ = true;
  configure_ = [](umbra::ui::UiConfig& config) {
    config.layout = umbra::ui::Layout::kTv;
  };
  const Layout tv = Compute(testing::Playing, Size{960, 540});
  EXPECT_FALSE(tv.volume_available);
  EXPECT_EQ(tv.Find(umbra::ui::ControlId::kVolume), nullptr);
  EXPECT_FALSE(tv.volume_hover);
}

TEST_F(LayoutTest, AnUnanchoredVolumeSliderRemainsInTheControlBar) {
  configure_ = [](umbra::ui::UiConfig& config) {
    config.hidden_controls = {"mute"};
  };
  const Layout layout = Compute(PlayingWithMenu, Size{960, 540});
  const ControlLayout* volume = layout.Find(umbra::ui::ControlId::kVolume);
  ASSERT_NE(volume, nullptr);
  EXPECT_FALSE(volume->vertical);
  EXPECT_FALSE(layout.volume_available);
  EXPECT_FALSE(layout.volume_hover);
  EXPECT_EQ(layout.HitTest(volume->hit.Centre()), volume->id);
}

TEST_F(LayoutTest, Under340DropsClockAndVolumeControls) {
  const Layout narrow = Compute(PlayingWithMenu, Size{320, 200});
  EXPECT_FALSE(narrow.time_box.has_value());
  EXPECT_EQ(narrow.Find(umbra::ui::ControlId::kMute), nullptr);
  EXPECT_EQ(narrow.Find(umbra::ui::ControlId::kVolume), nullptr);
  const ControlLayout* play = narrow.Find(umbra::ui::ControlId::kPlayPause);
  ASSERT_NE(play, nullptr);
  for (const auto id :
       {umbra::ui::ControlId::kSettings, umbra::ui::ControlId::kFullscreen}) {
    const ControlLayout* control = narrow.Find(id);
    ASSERT_NE(control, nullptr);
    EXPECT_FLOAT_EQ(control->hit.y, play->hit.y);
    EXPECT_LE(control->hit.Right(), 320.0F);
  }
}

TEST_F(LayoutTest, Under240KeepsCentredPlayFullscreenAndPassiveProgress) {
  const Layout wide = Compute(PlayingWithMenu, Size{240, 136});
  const Layout narrow = Relayout(Size{239, 136});
  EXPECT_FALSE(wide.minimal_track);
  EXPECT_NE(wide.Find(umbra::ui::ControlId::kSettings), nullptr);
  ASSERT_EQ(narrow.controls.size(), 2U);
  const ControlLayout* play = narrow.Find(umbra::ui::ControlId::kPlayPause);
  const ControlLayout* fullscreen =
      narrow.Find(umbra::ui::ControlId::kFullscreen);
  ASSERT_NE(play, nullptr);
  ASSERT_NE(fullscreen, nullptr);
  EXPECT_FLOAT_EQ(play->hit.Centre().x, 119.5F);
  EXPECT_FLOAT_EQ(play->hit.Centre().y, 136 * 0.46F);
  EXPECT_FLOAT_EQ(play->icon.width, 36.0F);
  EXPECT_GT(fullscreen->hit.y, play->hit.y);
  EXPECT_FLOAT_EQ(fullscreen->hit.Right(), 231.0F);
  ASSERT_EQ(narrow.minimal_track, Rect(0, 133, 239, 3));
  EXPECT_FALSE(narrow.HitTest(narrow.minimal_track->Centre()));
}

TEST_F(LayoutTest, ASingleRowLayoutMovesProgressUpBeforeDroppingTheClocks) {
  restyle_ = UseBaseTokenMetrics;
  theme_layout_ = testing::ExampleLayout("thread", "inline");
  time_mode_ = umbra::ui::TimeMode::kSplitRemaining;
  umbra::theme::Selection selection;
  selection.contexts.density = "tablet";
  const Layout layout = Compute(PlayingWithMenu, Size{480, 270}, selection);
  const ControlLayout* seek = layout.Find(umbra::ui::ControlId::kSeekBar);
  const ControlLayout* play = layout.Find(umbra::ui::ControlId::kPlayPause);
  const ControlLayout* fullscreen =
      layout.Find(umbra::ui::ControlId::kFullscreen);
  ASSERT_NE(seek, nullptr);
  ASSERT_NE(play, nullptr);
  ASSERT_NE(fullscreen, nullptr);
  EXPECT_FLOAT_EQ(seek->hit.Bottom(), play->hit.y);
  EXPECT_FLOAT_EQ(seek->hit.x, style_.medium);
  EXPECT_FLOAT_EQ(seek->hit.Right(), 480.0F - style_.medium);
  EXPECT_FLOAT_EQ(fullscreen->hit.y, play->hit.y);
  EXPECT_TRUE(layout.time_box.has_value());
  EXPECT_TRUE(layout.secondary_time_box.has_value());
}

TEST_F(LayoutTest, CompactLiveControlsPutProgressInItsOwnRowAndHidePip) {
  using umbra::ui::ControlId;
  theme_layout_ = testing::ExampleLayout("thread", "inline");
  const Layout wide = Compute(
      [](umbra::ui::Harness& harness) {
        testing::LiveBehind(harness);
        harness.Send(umbra::ui::PresentationAvailabilityChanged{
            .mode = umbra::ui::PresentationMode::kPictureInPicture,
            .available = true});
      },
      Size{620, 350});
  const Layout compact = Relayout(Size{619, 350});
  ASSERT_NE(wide.Find(ControlId::kPictureInPicture), nullptr);
  EXPECT_EQ(compact.Find(ControlId::kPictureInPicture), nullptr);
  ASSERT_NE(wide.Find(ControlId::kSeekBar), nullptr);
  ASSERT_NE(wide.Find(ControlId::kPlayPause), nullptr);
  ASSERT_NE(compact.Find(ControlId::kSeekBar), nullptr);
  ASSERT_NE(compact.Find(ControlId::kPlayPause), nullptr);
  EXPECT_FLOAT_EQ(wide.Find(ControlId::kSeekBar)->hit.y,
                  wide.Find(ControlId::kPlayPause)->hit.y);
  EXPECT_LE(compact.Find(ControlId::kSeekBar)->hit.Bottom(),
            compact.Find(ControlId::kPlayPause)->hit.y);
}

TEST_F(LayoutTest, Under480KeepsElapsedTimeAndUnder340RemovesIt) {
  const Layout full = Compute(testing::Playing, Size{480, 270});
  EXPECT_FALSE(full.elapsed_time_only);
  const Layout small = Relayout(Size{479, 270});
  ASSERT_TRUE(small.time_box);
  EXPECT_TRUE(small.elapsed_time_only);
  EXPECT_EQ(TimeText(snapshot_->seek_bar, time_mode_, TimeSide::kPrimary,
                     small.combined_time, 228'000'000, catalogue_, false,
                     small.elapsed_time_only),
            "3:48");
  EXPECT_TRUE(Relayout(Size{340, 270}).time_box.has_value());
  EXPECT_FALSE(Relayout(Size{339, 270}).time_box.has_value());
}

TEST_F(LayoutTest, AnUprightThemedWindowKeepsTheClockAndDropsTheSound) {
  using umbra::ui::ControlId;
  configure_ = [](umbra::ui::UiConfig& config) {
    config.centre_play = umbra::ui::CentrePlay::kBare;
    config.control_spacing = umbra::ui::ControlSpacing{.gap_px = 16,
                                                       .button_gap_px = 20,
                                                       .row_gap_px = 12,
                                                       .side_px = 20,
                                                       .bottom_px = 14};
  };
  for (const bool one_row : {false, true}) {
    SCOPED_TRACE(one_row);
    theme_layout_ = one_row ? testing::ExampleLayout("thread", "inline")
                            : testing::DefaultTheme().layout;
    time_mode_ = umbra::ui::TimeMode::kElapsedTotal;
    static_cast<void>(Compute(PlayingWithMenu, Size{330, 587}));
    for (const Size size : {Size{330, 587}, Size{480, 800}, Size{800, 1000}}) {
      SCOPED_TRACE(size.width);
      const Layout upright = Relayout(size);
      EXPECT_EQ(upright.viewport_controls,
                umbra::ui::ViewportControls::kUpright);
      EXPECT_TRUE(upright.time_box.has_value());
      EXPECT_EQ(upright.elapsed_time_only, one_row);
      ASSERT_TRUE(upright.centre_play.has_value());
      EXPECT_FLOAT_EQ(upright.centre_play->box.width, 72);
      EXPECT_FLOAT_EQ(upright.centre_play->box.Centre().y, size.height / 2);
      for (const ControlId id : {ControlId::kMute, ControlId::kVolume,
                                 ControlId::kPictureInPicture}) {
        EXPECT_EQ(upright.Find(id), nullptr);
      }
      EXPECT_NE(upright.Find(ControlId::kSettings), nullptr);
      EXPECT_NE(upright.Find(ControlId::kFullscreen), nullptr);
    }
    EXPECT_FALSE(Relayout(Size{330, 330}).time_box.has_value());
    time_mode_ = umbra::ui::TimeMode::kSplitRemaining;
    EXPECT_FALSE(Compute(PlayingWithMenu, Size{480, 800}).elapsed_time_only);
    EXPECT_NE(Relayout(Size{800, 450}).Find(ControlId::kMute), nullptr);
  }
}

TEST_F(LayoutTest, TokenModesChangeTheMetricsWithoutRendererChanges) {
  umbra::theme::Selection tv;
  tv.contexts.density = "tv";
  const Layout desktop = Compute(testing::Paused, Size{960, 540});
  const Layout big = Compute(testing::Paused, Size{960, 540}, tv);
  EXPECT_GT(big.controls.front().hit.height, 0.0F);
  EXPECT_GT(big.band.height, desktop.band.height);
}

TEST_F(LayoutTest, ErrorPanelIsCentredInBothReadingDirections) {
  const Layout layout = Compute(testing::Failed, Size{480, 270});
  ASSERT_TRUE(layout.error.has_value());
  const Rect panel = layout.error->panel;
  EXPECT_NEAR(panel.Centre().x, 240.0F, 0.5F);
  EXPECT_NEAR(panel.Centre().y, 135.0F, 0.5F);
  EXPECT_NEAR(layout.error->icon.Centre().x, panel.Centre().x, 0.5F);
  ASSERT_FALSE(layout.error->title.empty());
  EXPECT_FALSE(layout.error->title.front().shaped.glyphs.empty());
  const Layout mirrored =
      Compute(testing::Failed, Size{480, 270}, {}, Locale::kPseudoMirrored);
  ASSERT_TRUE(mirrored.error.has_value());
  EXPECT_NEAR(mirrored.error->icon.Centre().x, 240.0F, 0.5F);
}

TEST_F(LayoutTest, ErrorTextWrapsToStayInsideThePanelAtNarrowViewports) {
  const std::vector<Locale> locales = {
      Locale::kEnglish, Locale::kSpanish,        Locale::kCatalan,
      Locale::kRussian, Locale::kPseudoAccented, Locale::kPseudoMirrored};
  for (const Locale locale : locales) {
    for (const float width : {400.0F, 320.0F, 200.0F, 120.0F}) {
      for (auto* scenario : {&testing::Failed<umbra::ui::Harness>,
                             &testing::FailedOther<umbra::ui::Harness>}) {
        SCOPED_TRACE(::testing::Message()
                     << "locale " << static_cast<int>(locale) << " width "
                     << width);
        const Layout layout = Compute(scenario, Size{width, 270}, {}, locale);
        ASSERT_TRUE(layout.error.has_value());
        const ErrorLayout& error = *layout.error;
        EXPECT_GE(error.panel.x, 0.0F);
        EXPECT_LE(error.panel.Right(), width + 0.01F);
        ASSERT_FALSE(error.title.empty());
        EXPECT_EQ(error.message.empty(), width < 340.0F);
        for (const std::vector<TextBlock>* group :
             {&error.title, &error.message}) {
          for (const TextBlock& line : *group) {
            const float advance = line.shaped.advance * line.font_size;
            EXPECT_GE(line.origin.x, error.panel.x) << line.text;
            EXPECT_LE(line.origin.x + advance, error.panel.Right() + 0.01F)
                << line.text;
            EXPECT_LE(line.origin.y, error.panel.Bottom()) << line.text;
          }
        }
      }
    }
  }
}

TEST_F(LayoutTest, FatalErrorCodeIsSeparateFromItsLocalisedAdvice) {
  const Layout retryable = Compute(testing::Failed, Size{480, 270});
  ASSERT_TRUE(retryable.error.has_value());
  EXPECT_EQ(retryable.error->heading, "Can’t connect");
  EXPECT_EQ(retryable.error->advice, "Check your connection, then try again.");
  EXPECT_EQ(retryable.error->code, "LUX-1001");
  ASSERT_EQ(retryable.error->buttons.size(), 2U);
  EXPECT_EQ(retryable.error->buttons.front().action, ErrorAction::kRetry);
  EXPECT_EQ(retryable.error->buttons.back().action, ErrorAction::kCopy);

  const Layout other = Compute(testing::FailedOther, Size{320, 270});
  ASSERT_TRUE(other.error.has_value());
  EXPECT_EQ(other.error->heading, "Something went wrong");
  EXPECT_EQ(other.error->advice, "Close the video and open it again.");
  EXPECT_TRUE(other.error->message.empty());
  EXPECT_EQ(other.error->code, "LUX-2001");
  ASSERT_EQ(other.error->buttons.size(), 1U);
  EXPECT_EQ(other.error->buttons.front().action, ErrorAction::kCopy);
}

TEST_F(LayoutTest, FatalErrorActionsFitAShortViewport) {
  const Size viewport{640, 110};
  const Layout layout = Compute(testing::Failed, viewport);
  ASSERT_TRUE(layout.error.has_value());
  const auto& error = *layout.error;
  ASSERT_EQ(error.buttons.size(), 2U);
  EXPECT_LE(error.panel.Bottom(), viewport.height);
  for (const ErrorButton& button : error.buttons) {
    EXPECT_GE(button.hit.y, 0);
    EXPECT_LE(button.hit.Bottom(), viewport.height);
  }
}

TEST(TextWrapTest, KeepsShortTextOnOneLineAndWrapsAtSpaces) {
  const TextShaper& shaper = Shaper();
  const std::string text = "Playback stopped. Error 2001.";
  const float full = shaper.Shape(text, TextDirection::kLeftToRight).advance;
  EXPECT_EQ(WrapText(shaper, TextDirection::kLeftToRight, text, 1.0F, full + 1),
            std::vector<std::string>{text});
  EXPECT_EQ(WrapText(shaper, TextDirection::kLeftToRight, text, 1.0F, 0.0F),
            std::vector<std::string>{text});
  const std::vector<std::string> lines =
      WrapText(shaper, TextDirection::kLeftToRight, text, 1.0F, full * 0.6F);
  ASSERT_GT(lines.size(), 1U);
  std::string joined;
  for (const std::string& line : lines) {
    EXPECT_LE(shaper.Shape(line, TextDirection::kLeftToRight).advance,
              full * 0.6F);
    joined += joined.empty() ? line : " " + line;
  }
  EXPECT_EQ(joined, text);
}

TEST(TextWrapTest, BreaksOverlongWordsOnCodePointBoundaries) {
  const TextShaper& shaper = Shaper();
  const std::string word = "Воспроизведение";
  const float full = shaper.Shape(word, TextDirection::kLeftToRight).advance;
  const std::vector<std::string> lines =
      WrapText(shaper, TextDirection::kLeftToRight, word, 1.0F, full / 3);
  ASSERT_GT(lines.size(), 1U);
  std::string joined;
  for (const std::string& line : lines) {
    EXPECT_FALSE(line.empty());
    EXPECT_NE(static_cast<unsigned char>(line.front()) & 0xC0, 0x80);
    joined += line;
  }
  EXPECT_EQ(joined, word);
}

TEST(TextWrapTest, CollapsesRepeatedSpacesAndNeverReturnsNoLines) {
  const TextShaper& shaper = Shaper();
  EXPECT_EQ(
      WrapText(shaper, TextDirection::kLeftToRight, "   ", 1.0F, 0.001F).size(),
      1U);
  const std::vector<std::string> lines =
      WrapText(shaper, TextDirection::kLeftToRight, "aa    bb", 1.0F, 0.001F);
  for (const std::string& line : lines) {
    EXPECT_FALSE(line.empty());
  }
}

TEST_F(LayoutTest, AnUnbreakableErrorTitleWordIsBrokenAtCharacterBoundaries) {
  const Layout layout =
      Compute(testing::FailedOther, Size{60, 270}, {}, Locale::kRussian);
  ASSERT_TRUE(layout.error.has_value());
  std::string joined;
  for (const TextBlock& line : layout.error->title) {
    joined += line.text;
    EXPECT_FALSE(line.text.empty());
  }
  EXPECT_NE(joined.find("пошло"), std::string::npos);
}

TEST_F(LayoutTest, SpinnerOnlyAppearsWhileBuffering) {
  EXPECT_FALSE(Compute(testing::Playing, Size{480, 270}).spinner.has_value());
  const Layout layout = Compute(testing::Buffering, Size{480, 270});
  ASSERT_TRUE(layout.spinner.has_value());
  EXPECT_NEAR(layout.spinner->centre.x, 240.0F, 0.01F);
}

TEST_F(LayoutTest, AThemeSizesTheSpinner) {
  configure_ = [](umbra::ui::UiConfig& config) { config.spinner_size_px = 56; };
  theme_layout_ = testing::ExampleLayout("thread", "inline");
  const auto side = [&](Size viewport) {
    const Layout layout = Compute(testing::Buffering, viewport);
    return layout.spinner.has_value() ? layout.spinner->side : 0.0F;
  };
  EXPECT_FLOAT_EQ(side(Size{960, 540}), 56);
  EXPECT_FLOAT_EQ(side(Size{479, 270}), 40);
  EXPECT_FLOAT_EQ(side(Size{239, 135}), 28);
  EXPECT_FLOAT_EQ(side(Size{360, 640}), 56);
}

TEST_F(LayoutTest, HitTestAndSliderFractions) {
  const Layout layout = Compute(testing::Playing, Size{480, 270});
  const ControlLayout* seek = layout.Find(umbra::ui::ControlId::kSeekBar);
  ASSERT_NE(seek, nullptr);
  EXPECT_EQ(layout.HitTest(seek->hit.Centre()), umbra::ui::ControlId::kSeekBar);
  EXPECT_FALSE(layout.HitTest(Point{1, 1}).has_value());
  EXPECT_DOUBLE_EQ(SliderFraction(*seek, seek->track.x - 50), 0.0);
  EXPECT_DOUBLE_EQ(SliderFraction(*seek, seek->track.Right() + 50), 1.0);
  EXPECT_NEAR(SliderFraction(*seek, seek->track.x + (seek->track.width / 2)),
              0.5, 1e-6);
}

void EndedVideo(umbra::ui::Harness& harness) {
  testing::Start(harness);
  harness.Send(umbra::ui::PlaybackEnded{});
}

void EndedVideoWithPostroll(umbra::ui::Harness& harness) {
  EndedVideo(harness);
  harness.Send(umbra::ui::AdBreakStarted{});
}

TEST_F(LayoutTest, EndedVideoPlacesReplayInTheCentreAndInTheBar) {
  using umbra::ui::ControlId;
  const Layout layout = Compute(EndedVideo, Size{640, 360});
  const ControlLayout* centre = layout.Find(ControlId::kReplayCentre);
  const ControlLayout* bar = layout.Find(ControlId::kPlayPause);
  ASSERT_NE(centre, nullptr);
  ASSERT_NE(bar, nullptr);
  EXPECT_EQ(centre->hit, (Rect{284, 144, 72, 72}));
  EXPECT_EQ(centre->icon, (Rect{292, 152, 56, 56}));
  EXPECT_EQ(centre->icon_id, IconId::kReplay);
  EXPECT_EQ(bar->icon_id, IconId::kReplay);
  EXPECT_EQ(layout.HitTest(centre->hit.Centre()), ControlId::kReplayCentre);
  EXPECT_EQ(layout.HitTest(bar->hit.Centre()), ControlId::kPlayPause);
  EXPECT_EQ(
      Compute(testing::Playing, Size{640, 360}).Find(ControlId::kReplayCentre),
      nullptr);
  EXPECT_EQ(Compute(EndedVideoWithPostroll, Size{640, 360})
                .Find(ControlId::kReplayCentre),
            nullptr);
}

TEST_F(LayoutTest, ReplayResizesWithTheWindowWidth) {
  using umbra::ui::ControlId;
  struct Case {
    float width;
    float centre_fraction;
    float icon_width;
  };
  constexpr std::array<Case, 4> cases{{
      {.width = 580, .centre_fraction = 0.5F, .icon_width = 54},
      {.width = 400, .centre_fraction = 0.41F, .icon_width = 40},
      {.width = 300, .centre_fraction = 0.41F, .icon_width = 40},
      {.width = 230, .centre_fraction = 0.41F, .icon_width = 40},
  }};
  for (const auto& [width, centre_fraction, icon_width] : cases) {
    const Size viewport{width, width < 240 ? 114.0F : 360.0F};
    const Layout layout = Compute(EndedVideo, viewport);
    const ControlLayout* centre = layout.Find(ControlId::kReplayCentre);
    ASSERT_NE(centre, nullptr) << width;
    EXPECT_FLOAT_EQ(centre->hit.Centre().x, width / 2);
    EXPECT_FLOAT_EQ(centre->hit.Centre().y, viewport.height * centre_fraction);
    EXPECT_FLOAT_EQ(centre->icon.width, icon_width);
    if (width < 240) {
      EXPECT_EQ(layout.Find(ControlId::kPlayPause), nullptr);
    }
  }
}

TEST_F(LayoutTest, ReplayDiscKeepsTheTargetAndUsesASmallerGlyph) {
  const std::array<float, 7> widths{640, 620, 619, 560, 400, 300, 200};
  for (const float width : widths) {
    const Size viewport{width, 360};
    replay_disc_.reset();
    const Layout plain = Compute(EndedVideo, viewport);
    const ControlLayout* plain_centre =
        plain.Find(umbra::ui::ControlId::kReplayCentre);
    ASSERT_NE(plain_centre, nullptr) << width;
    replay_disc_.emplace().kind = umbra::theme::SurfaceKind::kSolid;
    const Layout disc = Compute(EndedVideo, viewport);
    const ControlLayout* centre =
        disc.Find(umbra::ui::ControlId::kReplayCentre);
    ASSERT_NE(centre, nullptr) << width;
    EXPECT_EQ(centre->hit, plain_centre->hit);
    EXPECT_EQ(centre->icon.Centre(), centre->hit.Centre());
    EXPECT_FLOAT_EQ(centre->icon.width, width < 620 ? 30 : 36) << width;
  }
}

TEST_F(LayoutTest, BothReplayButtonsActivateThroughDesktopInput) {
  using umbra::ui::ControlId;
  const auto dispatch = [this](const std::vector<umbra::ui::Input>& inputs) {
    for (const auto& input : inputs) {
      harness_->Send(input);
    }
  };
  const auto plays = [this] {
    return std::ranges::any_of(
        harness_->Effects(), [](const umbra::ui::SequencedEffect& effect) {
          return std::holds_alternative<umbra::ui::PlayerPlay>(effect.effect);
        });
  };
  for (const ControlId id : {ControlId::kReplayCentre, ControlId::kPlayPause}) {
    for (const SDL_MouseID device : {SDL_MouseID{1}, SDL_TOUCH_MOUSEID}) {
      const Layout layout = Compute(EndedVideo, Size{640, 360});
      harness_->ClearEffects();
      const ControlLayout* control = layout.Find(id);
      ASSERT_NE(control, nullptr);
      const Point point = control->hit.Centre();
      SDL_Event button{};
      button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
      button.button.button = SDL_BUTTON_LEFT;
      button.button.which = device;
      button.button.x = point.x;
      button.button.y = point.y;
      InputTranslator translator;
      dispatch(translator.Translate(button, layout, true));
      dispatch(Release(translator, button, layout, true, {}));
      EXPECT_TRUE(plays());
    }
    const Layout layout = Compute(EndedVideo, Size{640, 360});
    harness_->ClearEffects();
    harness_->Send(umbra::ui::FocusControl{.id = id});
    const auto snapshot = harness_->Snapshot();
    ASSERT_NE(snapshot, nullptr);
    ASSERT_EQ(snapshot->focus.target, id);
    SDL_Event enter{};
    enter.type = SDL_EVENT_KEY_DOWN;
    enter.key.key = SDLK_RETURN;
    InputTranslator translator;
    dispatch(translator.Translate(enter, layout, true));
    EXPECT_TRUE(plays());
  }
}

void EndedBroadcast(umbra::ui::Harness& harness, std::int64_t window_us) {
  harness.Prepare(true);
  harness.Send(umbra::ui::DurationChanged{.duration_us = 0, .live = true});
  harness.Send(umbra::ui::SeekableChanged{.start_us = 0, .end_us = window_us});
  harness.Send(umbra::ui::PlaybackStarted{});
  harness.Send(umbra::ui::DurationChanged{.duration_us = window_us});
  harness.Send(umbra::ui::PlaybackEnded{});
}

void EndedRewindableBroadcast(umbra::ui::Harness& harness) {
  EndedBroadcast(harness, 60'000'000);
}

void EndedBroadcastWithoutRewind(umbra::ui::Harness& harness) {
  EndedBroadcast(harness, 10'000'000);
}

TEST_F(LayoutTest, AFinishedBroadcastSaysSoWhereTheDesignPutsIt) {
  struct Case {
    Size viewport;
    float under_replay = 0;
    float alone = 0;
    float font = 0;
  };
  constexpr std::array<Case, 4> kCases{
      {{.viewport = {960, 540}, .under_replay = 320, .alone = 258, .font = 16},
       {.viewport = {560, 315},
        .under_replay = 191.5F,
        .alone = 191.5F,
        .font = 16},
       {.viewport = {400, 225},
        .under_replay = 124.25F,
        .alone = 102.5F,
        .font = 14},
       {.viewport = {220, 124},
        .under_replay = 82.84F,
        .alone = 54,
        .font = 11.5F}}};
  for (const Case& expected : kCases) {
    const float width = expected.viewport.width;
    const Layout replayable =
        Compute(EndedRewindableBroadcast, expected.viewport);
    EXPECT_NE(replayable.Find(umbra::ui::ControlId::kReplayCentre), nullptr)
        << width;
    ASSERT_TRUE(replayable.live_ended.has_value()) << width;
    EXPECT_EQ(replayable.live_ended->message, "This live stream has ended");
    EXPECT_NEAR(replayable.live_ended->box.y, expected.under_replay, 0.01F)
        << width;
    ASSERT_FALSE(replayable.live_ended->lines.empty()) << width;
    for (const TextBlock& line : replayable.live_ended->lines) {
      EXPECT_FLOAT_EQ(line.font_size, expected.font) << width;
      EXPECT_NEAR(line.origin.x + (line.shaped.advance * line.font_size / 2),
                  width / 2, 0.01F)
          << width;
    }
    const Layout alone =
        Compute(EndedBroadcastWithoutRewind, expected.viewport);
    EXPECT_EQ(alone.Find(umbra::ui::ControlId::kReplayCentre), nullptr)
        << width;
    ASSERT_TRUE(alone.live_ended.has_value()) << width;
    EXPECT_NEAR(alone.live_ended->box.y, expected.alone, 0.01F) << width;
    EXPECT_EQ(alone.Find(umbra::ui::ControlId::kSeekBar), nullptr) << width;
    EXPECT_EQ(alone.Find(umbra::ui::ControlId::kSettings), nullptr) << width;
    EXPECT_FALSE(alone.time_box.has_value()) << width;
  }
}

TEST_F(LayoutTest, TheEndedBroadcastLineStaysClearOfFullScreenWhenTiny) {
  const Layout layout = Compute(EndedRewindableBroadcast, Size{220, 124});
  const ControlLayout* way_out = layout.Find(umbra::ui::ControlId::kFullscreen);
  ASSERT_NE(way_out, nullptr);
  ASSERT_TRUE(layout.live_ended.has_value());
  EXPECT_TRUE(layout.live_ended->box.Intersected(way_out->hit).Empty());
  EXPECT_LE(layout.live_ended->box.Bottom(), 124.0F);
}

TEST_F(LayoutTest, AFinishedBroadcastWithoutRewindHasNoBar) {
  for (const Size size : {Size{220, 124}, Size{400, 225}, Size{960, 540}}) {
    const Layout layout = Compute(EndedBroadcastWithoutRewind, size);
    EXPECT_TRUE(layout.controls.empty()) << size.width;
    ASSERT_TRUE(layout.live_ended.has_value());
    EXPECT_EQ(layout.live_ended->lines.size(), 1U) << size.width;
  }
}

TEST_F(LayoutTest, OnlyAFinishedBroadcastSaysThatItEnded) {
  constexpr Size kViewport{640, 360};
  EXPECT_FALSE(Compute(testing::LiveBehind, kViewport).live_ended.has_value());
  EXPECT_FALSE(Compute(testing::Playing, kViewport).live_ended.has_value());
  EXPECT_FALSE(Compute(EndedVideo, kViewport).live_ended.has_value());
}

TEST_F(LayoutTest, ScreenReadersHearThatTheBroadcastEnded) {
  const Layout layout = Compute(EndedRewindableBroadcast, Size{640, 360});
  ASSERT_TRUE(layout.live_ended.has_value());
  AccessibilityInput input;
  input.view_model = snapshot_.get();
  input.layout = &layout;
  input.catalogue = &catalogue_;
  const AccessibilityTree tree = BuildAccessibilityTree(input);
  const AccessibleNode* status = tree.Find(kAccessibleLiveEndedId);
  ASSERT_NE(status, nullptr);
  EXPECT_EQ(status->role, AccessibleRole::kStatus);
  EXPECT_EQ(status->name, "This live stream has ended");
}

void EndedBroadcastUnderStatistics(umbra::ui::Harness& harness) {
  EndedRewindableBroadcast(harness);
  harness.Send(umbra::ui::ShowStatisticsCode{});
  for (const umbra::ui::Direction direction : umbra::ui::kStatisticsCode) {
    harness.Send(umbra::ui::EnterStatisticsCode{.direction = direction});
  }
  harness.AdvanceMillis(560);
}

TEST_F(LayoutTest, ScreenReadersSkipTheEndedBroadcastBehindSmallStatistics) {
  configure_ = [](umbra::ui::UiConfig& config) { config.statistics = true; };
  Compute(EndedBroadcastUnderStatistics, Size{400, 225});
  const StatisticsReadings readings;
  LayoutInput placement;
  placement.viewport = Size{400, 225};
  placement.view_model = snapshot_.get();
  placement.style = &style_;
  placement.shaper = &Shaper();
  placement.catalogue = &catalogue_;
  placement.statistics_readings = &readings;
  const Layout layout = ComputeLayout(placement);
  ASSERT_TRUE(layout.statistics_panel.has_value());
  ASSERT_TRUE(layout.statistics_panel->small);
  AccessibilityInput input;
  input.view_model = snapshot_.get();
  input.layout = &layout;
  input.catalogue = &catalogue_;
  EXPECT_EQ(BuildAccessibilityTree(input).Find(kAccessibleLiveEndedId),
            nullptr);
}

TEST_F(LayoutTest, TheLiveBadgeReturnsToLiveByMouseFingerAndKeyboard) {
  using umbra::ui::ControlId;
  const auto dispatch = [this](const std::vector<umbra::ui::Input>& inputs) {
    for (const auto& input : inputs) {
      harness_->Send(input);
    }
  };
  const auto returns = [this] {
    return std::ranges::count_if(
        harness_->Effects(), [](const umbra::ui::SequencedEffect& effect) {
          return std::holds_alternative<umbra::ui::PlayerSeekToLive>(
              effect.effect);
        });
  };
  for (const SDL_MouseID device : {SDL_MouseID{1}, SDL_TOUCH_MOUSEID}) {
    const Layout layout = Compute(testing::LiveBehind, Size{640, 360});
    harness_->ClearEffects();
    const ControlLayout* badge = layout.Find(ControlId::kLive);
    ASSERT_NE(badge, nullptr);
    const Point point = badge->hit.Centre();
    SDL_Event button{};
    button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    button.button.button = SDL_BUTTON_LEFT;
    button.button.which = device;
    button.button.x = point.x;
    button.button.y = point.y;
    InputTranslator translator;
    dispatch(translator.Translate(button, layout, true));
    dispatch(Release(translator, button, layout, true, {}));
    EXPECT_EQ(returns(), 1) << device;
  }
  const Layout layout = Compute(testing::LiveBehind, Size{640, 360});
  harness_->ClearEffects();
  harness_->Send(umbra::ui::FocusControl{.id = ControlId::kLive});
  ASSERT_EQ(harness_->Snapshot()->focus.target, ControlId::kLive);
  SDL_Event enter{};
  enter.type = SDL_EVENT_KEY_DOWN;
  enter.key.key = SDLK_RETURN;
  InputTranslator translator;
  dispatch(translator.Translate(enter, layout, true));
  EXPECT_EQ(returns(), 1);
}

TEST_F(LayoutTest, TheLiveBadgeIsNamedAtTheEdgeAndBehindIt) {
  const auto name = [this](void (*scenario)(umbra::ui::Harness&)) {
    const Layout layout = Compute(scenario, Size{640, 360});
    AccessibilityInput input;
    input.view_model = snapshot_.get();
    input.layout = &layout;
    input.catalogue = &catalogue_;
    const AccessibilityTree tree = BuildAccessibilityTree(input);
    const auto badge =
        std::ranges::find_if(tree.nodes, [](const AccessibleNode& node) {
          return node.name == "LIVE" || node.name == "Go to live";
        });
    return badge == tree.nodes.end() ? std::string() : badge->name;
  };
  EXPECT_EQ(name(testing::LiveAtEdge), "LIVE");
  EXPECT_EQ(name(testing::LiveBehind), "Go to live");
}

class ComposeTest : public LayoutTest {
 protected:
  DrawList Run(void (*scenario)(umbra::ui::Harness&), float chrome_alpha,
               std::int64_t now_us = 0, Locale locale = Locale::kEnglish,
               bool touch_input = false) {
    const Layout layout = Compute(scenario, Size{480, 270}, {}, locale);
    layout_ = layout;
    FrameInput input;
    input.view_model = snapshot_.get();
    input.layout = &layout_;
    input.style = &style_;
    input.shaper = &Shaper();
    input.catalogue = &catalogue_;
    input.now_us = now_us;
    input.chrome_alpha = chrome_alpha;
    input.touch_input = touch_input;
    input.animator = animator_;
    return Compose(input);
  }

  DrawList DrawLayout(const Layout& layout, std::optional<Point> pointer = {}) {
    FrameInput input;
    input.view_model = snapshot_.get();
    input.layout = &layout;
    input.style = &style_;
    input.shaper = &Shaper();
    input.catalogue = &catalogue_;
    input.interaction.pointer = pointer;
    input.chrome_alpha = 1;
    input.glass_surfaces = glass_surfaces_;
    input.viewport = layout.viewport;
    return Compose(input);
  }

  DrawList RunSurfaces(const SurfaceStyle& surface, float chrome_alpha = 1) {
    layout_ = Compute(testing::Playing, Size{480, 270});
    EXPECT_FALSE(layout_.surfaces.empty());
    for (const SurfaceArea& area : layout_.surfaces) {
      style_.surfaces[area.surface] = surface;
    }
    FrameInput input;
    input.view_model = snapshot_.get();
    input.layout = &layout_;
    input.style = &style_;
    input.shaper = &Shaper();
    input.catalogue = &catalogue_;
    input.chrome_alpha = chrome_alpha;
    input.glass_surfaces = glass_surfaces_;
    return Compose(input);
  }

  static SurfaceStyle Surface(umbra::theme::SurfaceKind kind,
                              const Rgba& colour) {
    SurfaceStyle surface;
    surface.kind = kind;
    surface.colour = colour;
    return surface;
  }

  static SurfaceStyle Glass() {
    SurfaceStyle surface;
    surface.kind = umbra::theme::SurfaceKind::kGlass;
    surface.tint = Rgba{1, 0, 0, 0.25F};
    surface.fallback = Rgba{0, 1, 0, 1};
    surface.blur_radius = 24.0F;
    surface.filter.operations.at(0) = penumbra::VideoFilterOperation{
        .kind = penumbra::VideoFilterKind::kSaturate,
        .amount = 1.5F,
        .colour = {}};
    surface.filter.operation_count = 1;
    return surface;
  }

  static std::vector<GlassCommand> GlassOf(const DrawList& list) {
    std::vector<GlassCommand> glass;
    for (const DrawCommand& command : list.Commands()) {
      if (const auto* found = std::get_if<GlassCommand>(&command)) {
        glass.push_back(*found);
      }
    }
    return glass;
  }

  static std::size_t Fills(const DrawList& list, const Rgba& colour) {
    std::size_t count = 0;
    for (const DrawCommand& command : list.Commands()) {
      const auto* box = std::get_if<RoundedRectCommand>(&command);
      if (box != nullptr && box->fill == colour) {
        ++count;
      }
    }
    return count;
  }

  DrawList Captions(const std::vector<umbra::player::TextCue>& cues,
                    std::int64_t media_time_us) {
    return RunCaptions(cues, media_time_us, Size{480, 270});
  }

  DrawList RunCaptions(
      const std::vector<umbra::player::TextCue>& cues,
      std::int64_t media_time_us, Size viewport,
      penumbra::CaptionPreferences preferences = {}, Rect video_rect = {},
      float chrome_alpha = 0, CaptionLayoutOptions caption_layout = {},
      const CaptionFonts* fonts = nullptr,
      void (*scenario)(umbra::ui::Harness&) = testing::Playing) {
    layout_ = Compute(scenario, viewport);
    FrameInput input;
    input.view_model = snapshot_.get();
    input.layout = &layout_;
    input.style = &style_;
    input.shaper = &Shaper();
    input.catalogue = &catalogue_;
    input.chrome_alpha = chrome_alpha;
    input.viewport = viewport;
    input.video_rect = video_rect;
    input.caption_fonts = fonts;
    input.system_fallback = system_fallback_;
    input.captions = &cues;
    input.media_time_us = media_time_us;
    input.caption_preferences = preferences;
    input.caption_layout = caption_layout;
    return Compose(input);
  }

  DrawList RunBitmaps(
      const std::vector<std::shared_ptr<const umbra::player::BitmapCue>>&
          bitmaps,
      std::int64_t media_time_us, Size viewport, Rect video_rect = {},
      float chrome_alpha = 0, CaptionLayoutOptions caption_layout = {},
      penumbra::CaptionPreferences preferences = {}) {
    layout_ = Compute(testing::Playing, viewport);
    FrameInput input;
    input.view_model = snapshot_.get();
    input.layout = &layout_;
    input.style = &style_;
    input.shaper = &Shaper();
    input.catalogue = &catalogue_;
    input.chrome_alpha = chrome_alpha;
    input.viewport = viewport;
    input.video_rect = video_rect;
    input.caption_bitmaps = &bitmaps;
    input.media_time_us = media_time_us;
    input.caption_preferences = preferences;
    input.caption_layout = caption_layout;
    return Compose(input);
  }

  const ThemeAnimator* animator_ = nullptr;
  const SystemFallback* system_fallback_ = nullptr;
  bool glass_surfaces_ = false;
  Layout layout_;
};

TEST_F(ComposeTest, CustomReconnectThemesPaintGlassAndSolidSurfaces) {
  const auto reconnecting = [](umbra::ui::Harness& harness) {
    testing::Reconnecting(harness);
  };
  glass_surfaces_ = true;
  for (const std::string menu : {"sheet", "drawer"}) {
    SCOPED_TRACE(menu);
    settings_menu_ = menu;
    const DrawList plain = Run(reconnecting, 1);
    ASSERT_TRUE(layout_.reconnecting.has_value());
    EXPECT_FALSE(layout_.reconnecting->style.has_value());
    EXPECT_EQ(Fills(plain, kNoticeDrawerSurface), 0U);
    std::vector<umbra::theme::Diagnostic> diagnostics;
    auto files =
        umbra::theme::UnpackBundle(testing::DefaultBundle(), diagnostics);
    ASSERT_TRUE(files.has_value());
    using umbra::theme::manifest_testing::Edit;
    using umbra::theme::manifest_testing::Parse;
    using umbra::theme::manifest_testing::Serialise;
    auto manifest = Parse(files->at("theme.json"));
    Edit(manifest, "set", "/id",
         umbra::base::JsonValue{.value = "cat.lux.test.reconnecting." + menu});
    Edit(manifest, "set", "/settingsMenu",
         umbra::base::JsonValue{.value = menu});
    Edit(manifest, "set", "/reconnecting", Parse(R"("settingsMenu")"));
    Edit(manifest, "set", "/detailed", Parse("true"));
    files->at("theme.json") = Serialise(manifest);
    auto bundle = umbra::theme::PackBundle(*files, diagnostics);
    ASSERT_TRUE(bundle.has_value());
    auto feed = umbra::theme::LoadThemeBundle(
        *bundle, umbra::theme::EmbeddedContract(), {}, diagnostics);
    ASSERT_NE(feed, nullptr);
    auto style = StyleOf(*feed);
    ASSERT_TRUE(style.ok()) << style.status();
    style_ = *std::move(style);
    const Layout layout = Relayout(layout_.viewport);
    ASSERT_TRUE(layout.reconnecting.has_value());
    const ReconnectLayout& status = *layout.reconnecting;
    ASSERT_FALSE(status.detail.empty());
    const DrawList drawing = DrawLayout(layout);
    if (menu == "sheet") {
      EXPECT_EQ(status.style, CardStyle::kSheet);
      const auto glass = GlassOf(drawing);
      EXPECT_TRUE(std::ranges::any_of(glass, [&](const GlassCommand& card) {
        return card.rect == status.surface && card.tint == kNoticeSheetSurface;
      }));
    } else {
      EXPECT_EQ(status.style, CardStyle::kDrawer);
      EXPECT_EQ(Fills(drawing, kNoticeDrawerSurface), 1U);
    }
  }
}

TEST_F(ComposeTest, SeekPreviewShapesRightToLeftAndFitsOrOmitsItsTitle) {
  configure_ = [](umbra::ui::UiConfig& config) {
    config.progress_style =
        umbra::ui::ProgressStyle{.rest_height_px = 4, .awake_height_px = 7};
    config.progress_segments = umbra::ui::ProgressSegments::kChapters;
  };
  constexpr Size viewport{960, 540};
  static_cast<void>(Compute(testing::Playing, viewport));
  const auto measure = [](std::string_view text) {
    return Shaper().Shape(text, TextDirection::kAuto).advance *
           kSeekPreviewTextSize;
  };
  const std::string rtl = "פרק 12 סוף";
  const std::string long_title =
      "The extraordinarily long opening chapter spreads across the entire "
      "film without a single cut.";
  const std::string fitted =
      FitPreviewName(long_title, kSeekPreviewNameWidth, measure);
  ASSERT_TRUE(fitted.ends_with(kSeekPreviewEllipsis));
  ASSERT_GT(measure(long_title), kSeekPreviewNameWidth);
  ASSERT_LE(measure(fitted), kSeekPreviewNameWidth);

  const std::vector<std::pair<std::string_view, std::string_view>> cases = {
      {rtl, rtl}, {long_title, fitted}, {"", ""}};
  for (const auto& [title, expected] : cases) {
    SCOPED_TRACE(title);
    harness_->Send(umbra::ui::ChaptersChanged{
        .chapters = {{.start_us = 0,
                      .end_us = 600'000'000,
                      .title = std::string(title)}}});
    snapshot_ = harness_->Snapshot();
    const Layout layout = Relayout(viewport);
    const ControlLayout* seek = layout.Find(umbra::ui::ControlId::kSeekBar);
    ASSERT_NE(seek, nullptr);
    const DrawList drawing = DrawLayout(layout, seek->track.Centre());
    std::vector<std::uint32_t> clock_glyphs;
    std::vector<std::uint32_t> title_glyphs;
    for (const DrawCommand& command : drawing.Commands()) {
      const auto* glyph = std::get_if<GlyphCommand>(&command);
      if (glyph != nullptr && glyph->font_size == kSeekPreviewTextSize &&
          glyph->origin.y < seek->track.y &&
          glyph->origin.y > seek->track.y - 50) {
        (glyph->style.bold ? title_glyphs : clock_glyphs)
            .push_back(glyph->glyph);
      }
    }
    EXPECT_FALSE(clock_glyphs.empty());
    const TextDirection direction = title == rtl ? TextDirection::kRightToLeft
                                                 : TextDirection::kLeftToRight;
    std::vector<std::uint32_t> expected_glyphs;
    if (!expected.empty()) {
      for (const ShapedGlyph& glyph :
           Shaper().Shape(expected, direction).glyphs) {
        expected_glyphs.push_back(glyph.glyph);
      }
    }
    EXPECT_EQ(title_glyphs, expected_glyphs);
  }
}

TEST_F(ComposeTest, PaintsTheFinishedBroadcastInBoldEvenWithoutChrome) {
  for (const float chrome_alpha : {1.0F, 0.0F}) {
    const DrawList list = Run(EndedRewindableBroadcast, chrome_alpha);
    ASSERT_TRUE(layout_.live_ended.has_value());
    const Rect box = layout_.live_ended->box;
    const auto painted = std::ranges::count_if(
        list.Commands(), [&box](const DrawCommand& command) {
          const auto* glyph = std::get_if<GlyphCommand>(&command);
          return glyph != nullptr && glyph->style.bold &&
                 glyph->origin.y >= box.y && glyph->origin.y <= box.Bottom();
        });
    EXPECT_GT(painted, 0) << chrome_alpha;
  }
}

TEST_F(ComposeTest, ShadesTheWholeVideoAtEndUntilAnAdTakesOver) {
  const Rgba shade{4.0F / 255, 6.0F / 255, 16.0F / 255, 0.56F};
  const DrawList ended = Run(EndedVideo, 1);
  ASSERT_FALSE(ended.Commands().empty());
  const auto* background =
      std::get_if<RoundedRectCommand>(&ended.Commands().front());
  ASSERT_NE(background, nullptr);
  EXPECT_EQ(background->rect, (Rect{0, 0, 480, 270}));
  EXPECT_EQ(background->fill, shade);
  EXPECT_EQ(Fills(ended, shade), 1U);
  const auto* centre = layout_.Find(umbra::ui::ControlId::kReplayCentre);
  ASSERT_NE(centre, nullptr);
  const Rgba white{1, 1, 1, 1};
  EXPECT_TRUE(std::ranges::any_of(
      ended.Commands(), [centre, &white](const DrawCommand& command) {
        const auto* icon = std::get_if<IconCommand>(&command);
        return icon != nullptr && icon->icon == IconId::kReplay &&
               icon->rect == centre->icon && icon->color == white;
      }));
  EXPECT_EQ(Fills(Run(EndedVideoWithPostroll, 1), shade), 0U);

  const DrawList short_ended = RunCaptions(
      {}, 0, Size{480, 104}, {}, {}, 1, {}, nullptr,
      [](umbra::ui::Harness& harness) {
        EndedVideo(harness);
        harness.Send(umbra::ui::ReplayCentrePlacementChanged{.placed = false});
      });
  EXPECT_EQ(layout_.Find(umbra::ui::ControlId::kReplayCentre), nullptr);
  ASSERT_FALSE(short_ended.Commands().empty());
  const auto* short_background =
      std::get_if<RoundedRectCommand>(&short_ended.Commands().front());
  ASSERT_NE(short_background, nullptr);
  EXPECT_EQ(short_background->rect, (Rect{0, 0, 480, 104}));
  EXPECT_EQ(short_background->fill, shade);
}

TEST_F(ComposeTest, ReplaySitsOnTheThemesCentreDisc) {
  theme_layout_ = testing::ExampleLayout("thread", "inline");
  configure_ = [](umbra::ui::UiConfig& config) {
    config.centre_play = umbra::ui::CentrePlay::kDisc;
  };
  const DrawList ended = Run(EndedVideo, 1);
  const auto* centre = layout_.Find(umbra::ui::ControlId::kReplayCentre);
  ASSERT_NE(centre, nullptr);
  EXPECT_FLOAT_EQ(centre->icon.width, 30);
  EXPECT_TRUE(std::ranges::any_of(
      ended.Commands(), [centre](const DrawCommand& command) {
        const auto* disc = std::get_if<RoundedRectCommand>(&command);
        return disc != nullptr && disc->rect == centre->hit &&
               disc->fill == kCentrePlayDisc &&
               disc->radius == centre->hit.height / 2;
      }));
}

TEST_F(ComposeTest, PaintsTheReplayDiscUsingTheThemeSurfaceColour) {
  const Rgba colour{16.0F / 255, 18.0F / 255, 30.0F / 255, 0.62F};
  replay_disc_ = Surface(umbra::theme::SurfaceKind::kSolid, colour);
  const DrawList ended = Run(EndedVideo, 1);
  const auto* centre = layout_.Find(umbra::ui::ControlId::kReplayCentre);
  ASSERT_NE(centre, nullptr);
  EXPECT_TRUE(std::ranges::any_of(
      ended.Commands(), [centre, &colour](const DrawCommand& command) {
        const auto* disc = std::get_if<RoundedRectCommand>(&command);
        return disc != nullptr && disc->rect == centre->hit &&
               disc->fill == colour && disc->radius == centre->hit.height / 2;
      }));
}

TEST_F(ComposeTest, TheCentrePlayButtonSitsOnARoundGlassOrItsPlainDisc) {
  theme_layout_ = testing::ExampleLayout("thread", "inline");
  configure_ = [](umbra::ui::UiConfig& config) {
    config.centre_play = umbra::ui::CentrePlay::kGlass;
  };
  layout_ = Compute(testing::Paused, Size{960, 540});
  ASSERT_TRUE(layout_.centre_play.has_value());
  FrameInput input;
  input.view_model = snapshot_.get();
  input.layout = &layout_;
  input.style = &style_;
  input.shaper = &Shaper();
  input.catalogue = &catalogue_;
  input.chrome_alpha = 1;
  EXPECT_TRUE(GlassOf(Compose(input)).empty());
  EXPECT_EQ(Fills(Compose(input), kCentrePlayDisc), 1U);
  input.glass_surfaces = true;
  const auto glass = GlassOf(Compose(input));
  ASSERT_EQ(glass.size(), 1U);
  EXPECT_EQ(glass.front().rect, layout_.centre_play->box);
  EXPECT_FLOAT_EQ(glass.front().radius, 36);
  EXPECT_EQ(glass.front().blur_radius, kCentrePlayBlur);
  input.chrome_alpha = 0;
  EXPECT_TRUE(GlassOf(Compose(input)).empty());

  layout_ = Compute(testing::Paused, Size{239, 136});
  EXPECT_FALSE(layout_.centre_play.has_value());
  input.view_model = snapshot_.get();
  input.viewport = layout_.viewport;
  input.chrome_alpha = 1;
  EXPECT_EQ(Fills(Compose(input), kCentrePlayDisc), 1U);
}

TEST_F(ComposeTest, DrawsAGlassSurfaceAsGlassWhereGlassIsOn) {
  glass_surfaces_ = true;
  const DrawList list = RunSurfaces(Glass());
  const std::vector<GlassCommand> glass = GlassOf(list);
  ASSERT_EQ(glass.size(), layout_.surfaces.size());
  EXPECT_EQ(glass.front().rect, layout_.surfaces.front().area);
  EXPECT_EQ(glass.front().filter, Glass().filter);
  EXPECT_EQ(glass.front().blur_radius, 24.0F);
  EXPECT_EQ(glass.front().tint, Glass().tint);
  EXPECT_EQ(glass.front().fallback, Glass().fallback);
  EXPECT_FLOAT_EQ(glass.front().opacity, 1.0F);
  EXPECT_EQ(Fills(list, Glass().fallback), 0U);
}

TEST_F(ComposeTest, PaintsTheFallbackForAGlassSurfaceWhereGlassIsOff) {
  const DrawList list = RunSurfaces(Glass());
  EXPECT_TRUE(GlassOf(list).empty());
  EXPECT_EQ(Fills(list, Glass().fallback), layout_.surfaces.size());
}

TEST_F(ComposeTest, DrawsNoGlassOnceTheControlsAreHidden) {
  glass_surfaces_ = true;
  EXPECT_TRUE(GlassOf(RunSurfaces(Glass(), 0)).empty());
}

TEST_F(ComposeTest, PaintsSolidAndScrimSurfacesInTheirOwnColour) {
  const Rgba colour{0, 0, 1, 1};
  for (const umbra::theme::SurfaceKind kind :
       {umbra::theme::SurfaceKind::kSolid, umbra::theme::SurfaceKind::kScrim}) {
    const DrawList list = RunSurfaces(Surface(kind, colour));
    EXPECT_EQ(Fills(list, colour), layout_.surfaces.size());
  }
}

TEST_F(ComposeTest, PaintsNothingForASurfaceOfKindNone) {
  const std::size_t painted =
      RunSurfaces(Surface(umbra::theme::SurfaceKind::kSolid, Rgba{0, 0, 1, 1}))
          .Commands()
          .size();
  EXPECT_EQ(RunSurfaces(SurfaceStyle{}).Commands().size(),
            painted - layout_.surfaces.size());
}

TEST(SurfaceStyleTest, ReadsTheGlassBarOfAnOfficialTheme) {
  const std::optional<DesktopTheme> theme = testing::CommittedTheme("haze");
  ASSERT_TRUE(theme.has_value());
  const absl::StatusOr<Style> style = StyleOf(*theme->feed);
  ASSERT_TRUE(style.ok()) << style.status();
  const auto bar = style->surfaces.find("bar");
  ASSERT_NE(bar, style->surfaces.end());
  EXPECT_EQ(bar->second.kind, umbra::theme::SurfaceKind::kGlass);
  EXPECT_EQ(bar->second.blur_radius, 20.0F);
  ASSERT_EQ(bar->second.filter.operation_count, 1U);
  EXPECT_EQ(bar->second.filter.operations.at(0).kind,
            penumbra::VideoFilterKind::kSaturate);
  EXPECT_GT(bar->second.fallback.alpha, 0.0F);
}

float CaptionPaddingPx(const Style& style) {
  return std::round(CaptionLookFor(std::nullopt, {}).padding_em *
                    style.font_caption);
}

umbra::player::TextCue CaptionCue(std::string text) {
  umbra::player::TextCue cue;
  cue.start_time = 0;
  cue.end_time = 1;
  umbra::player::StyledTextRun run;
  run.text = std::move(text);
  cue.runs.push_back(std::move(run));
  return cue;
}

umbra::player::TextCue PercentLineCue(std::string text, double line) {
  auto cue = CaptionCue(std::move(text));
  cue.snap_to_lines = false;
  cue.line_auto = false;
  cue.line = line;
  return cue;
}

std::vector<Rect> CaptionBoxes(const DrawList& list) {
  std::vector<Rect> boxes;
  for (const DrawCommand& command : list.Commands()) {
    if (const auto* box = std::get_if<RoundedRectCommand>(&command)) {
      boxes.push_back(box->rect);
    }
  }
  return boxes;
}

std::shared_ptr<const ThemeSources> SpinningTheme() {
  auto theme = std::make_shared<ThemeSources>();
  umbra::theme::ResolvedTrack turn;
  turn.target = "icon";
  turn.property = umbra::theme::AnimationProperty::kRotate;
  const umbra::theme::ResolvedKeyframe first;
  umbra::theme::ResolvedKeyframe last;
  last.offset = 1;
  last.numbers = {360, 0};
  turn.keyframes = {first, last};
  umbra::theme::ResolvedAnimation loading;
  loading.is_loop = true;
  loading.duration_ms = 1000;
  loading.tracks = {turn};
  theme->animations.emplace("buffering", loading);
  theme->slots.emplace("buffering");
  return theme;
}

std::size_t DrawnSpinners(const DrawList& list) {
  return static_cast<std::size_t>(
      std::ranges::count_if(list.Commands(), [](const DrawCommand& command) {
        const auto* icon = std::get_if<IconCommand>(&command);
        return icon != nullptr && icon->icon == IconId::kSpinner;
      }));
}

TEST_F(ComposeTest, AThemeLoopTurnsTheSpinnerIconInsteadOfTheDots) {
  const DrawList dots = Run(testing::Buffering, 0);
  EXPECT_EQ(DrawnSpinners(dots), 0U);

  ThemeAnimator animator;
  animator.SetTheme(SpinningTheme());
  umbra::ui::ViewModel looping = *snapshot_;
  looping.animations.loops = {
      umbra::ui::AnimationLoop{.slot = umbra::ui::AnimationSlot::kBuffering,
                               .static_icon = false,
                               .reduced = false}};
  animator.Update(looping, 0);
  animator_ = &animator;
  const DrawList turned = Run(testing::Buffering, 0, 250'000);
  EXPECT_EQ(DrawnSpinners(turned), 1U);
  const bool moved =
      std::ranges::any_of(turned.Commands(), [](const DrawCommand& command) {
        return std::holds_alternative<PushMotionCommand>(command);
      });
  EXPECT_TRUE(moved);
}

void AnAdBreak(umbra::ui::Harness& harness) {
  harness.Prepare(true);
  harness.Send(umbra::ui::AdBreakStarted{.owner = umbra::ui::AdInputOwner::kUi,
                                         .skippable = true,
                                         .countdown_seconds = 7,
                                         .pod_index = 1,
                                         .pod_size = 3});
}

std::shared_ptr<const ThemeSources> SlidingTheme() {
  auto theme = std::make_shared<ThemeSources>();
  umbra::theme::ResolvedTrack rise;
  rise.target = "region";
  rise.property = umbra::theme::AnimationProperty::kTranslate;
  umbra::theme::ResolvedKeyframe first;
  first.numbers = {0, -1};
  umbra::theme::ResolvedKeyframe last;
  last.offset = 1;
  rise.keyframes = {first, last};
  umbra::theme::ResolvedAnimation show;
  show.duration_ms = 1000;
  show.tracks = {rise};
  rise.target = "icon";
  umbra::theme::ResolvedAnimation seek = show;
  seek.tracks = {rise};
  theme->animations.emplace("controls.show", show);
  theme->animations.emplace("seek", seek);
  theme->slots = {"controls.show", "seek"};
  return theme;
}

umbra::ui::ViewModel Starting(umbra::ui::AnimationSlot slot) {
  umbra::ui::ViewModel view_model;
  umbra::ui::AnimationStart start;
  start.sequence = 1;
  start.slot = slot;
  view_model.animations.starts.push_back(start);
  return view_model;
}

TEST_F(ComposeTest, SeekFeedbackStaysOffTheScreenDuringAnAd) {
  ThemeAnimator animator;
  animator.SetTheme(SlidingTheme());
  animator.Update(Starting(umbra::ui::AnimationSlot::kSeek), 0);
  animator_ = &animator;
  const auto feedback = [](const DrawList& list) {
    return std::ranges::any_of(list.Commands(), [](const DrawCommand& command) {
      const auto* icon = std::get_if<IconCommand>(&command);
      return icon != nullptr && icon->icon == IconId::kSeekForward;
    });
  };
  EXPECT_TRUE(feedback(Run(testing::Playing, 0, 100'000)));
  EXPECT_FALSE(feedback(Run(AnAdBreak, 0, 100'000)));
}

TEST_F(ComposeTest, MovingAdControlsAreClippedToTheAdBand) {
  ThemeAnimator animator;
  animator.SetTheme(SlidingTheme());
  animator.Update(Starting(umbra::ui::AnimationSlot::kControlsShow), 0);
  animator_ = &animator;
  const auto held = [this](const DrawList& list) {
    return std::ranges::any_of(
        list.Commands(), [this](const DrawCommand& command) {
          const auto* clip = std::get_if<PushClipCommand>(&command);
          return clip != nullptr && clip->rect == layout_.band;
        });
  };
  EXPECT_TRUE(held(Run(AnAdBreak, 1, 100'000)));
  EXPECT_FALSE(held(Run(AnAdBreak, 1, 5'000'000)));
  EXPECT_FALSE(held(Run(testing::Playing, 1, 100'000)));
}

TEST_F(ComposeTest, EachCueAsksForFontsInItsOwnTrackLanguage) {
  const auto provider = std::make_shared<testing::FakeSystemFonts>(
      std::vector<penumbra::SystemFont>{});
  const auto fonts = BuildInterfaceFonts(
      nullptr, nullptr, std::make_shared<const SystemFallback>(provider));
  ASSERT_TRUE(fonts.ok());
  const std::vector<umbra::player::TextCue> cues{CaptionCue("漢"),
                                                 CaptionCue("字")};
  const std::vector<std::string> languages{"ja", "ko"};
  layout_ = Compute(testing::Playing, Size{480, 270});
  FrameInput input;
  input.view_model = snapshot_.get();
  input.layout = &layout_;
  input.style = &style_;
  input.shaper = fonts->shaper.get();
  input.catalogue = &catalogue_;
  input.viewport = Size{480, 270};
  input.captions = &cues;
  input.caption_languages = languages;
  input.media_time_us = 500000;
  static_cast<void>(Compose(input));
  for (const auto& request : provider->Requests()) {
    if (request.code_point == U'漢') {
      EXPECT_EQ(request.language, "ja");
    }
    if (request.code_point == U'字') {
      EXPECT_EQ(request.language, "ko");
    }
  }
  EXPECT_EQ(std::ranges::count_if(provider->Requests(),
                                  [](const auto& request) {
                                    return request.code_point == U'漢' ||
                                           request.code_point == U'字';
                                  }),
            2);
}

TEST_F(ComposeTest, MirroredTimelineDrawsFromTheSameEdgeUsedForScrubbing) {
  const DrawList list = Run(testing::Playing, 1, 0, Locale::kPseudoMirrored);
  const ControlLayout* seek = layout_.Find(umbra::ui::ControlId::kSeekBar);
  ASSERT_NE(seek, nullptr);
  std::vector<double> fractions;
  for (const DrawCommand& command : list.Commands()) {
    const auto* box = std::get_if<RoundedRectCommand>(&command);
    if (box != nullptr && box->rect.y == seek->track.y &&
        box->rect.height == seek->track.height &&
        box->rect.width < seek->track.width) {
      EXPECT_FLOAT_EQ(box->rect.Right(), seek->track.Right());
      fractions.push_back(SliderFraction(*seek, box->rect.x));
    }
  }
  ASSERT_EQ(fractions.size(), 2U);
  EXPECT_NEAR(fractions[0], 330.0 / 600, 0.00001);
  EXPECT_NEAR(fractions[1], 228.0 / 600, 0.00001);
}

TEST_F(ComposeTest, PaintsAuthoredRunBackgroundsInsteadOfTheScrim) {
  auto cue = CaptionCue("Boxed");
  cue.runs[0].has_background_color = true;
  cue.runs[0].background_argb = 0xFF336699U;
  const DrawList list = Captions({cue}, 500000);
  const auto* fill = std::get_if<RoundedRectCommand>(list.Commands().data());
  ASSERT_NE(fill, nullptr);
  EXPECT_NEAR(fill->fill.red, 0x33 / 255.0F, 0.001F);
  EXPECT_NEAR(fill->fill.green, 0x66 / 255.0F, 0.001F);
  EXPECT_NEAR(fill->fill.blue, 0x99 / 255.0F, 0.001F);
  EXPECT_FLOAT_EQ(fill->fill.alpha, 1.0F);
  const auto* glyph = std::get_if<GlyphCommand>(&list.Commands()[1]);
  ASSERT_NE(glyph, nullptr);
  EXPECT_GE(fill->rect.x, 0.0F);
  EXPECT_FLOAT_EQ(fill->radius, 0.0F);
}

TEST_F(ComposeTest, KeepsTheScrimWhenOnlySomeRunsHaveABackground) {
  auto cue = CaptionCue("Plain");
  umbra::player::StyledTextRun marked;
  marked.text = " marked";
  marked.has_background_color = true;
  marked.background_argb = 0xFFFF0000U;
  cue.runs.push_back(marked);
  const DrawList list = Captions({cue}, 500000);
  const auto boxes = CaptionBoxes(list);
  ASSERT_EQ(boxes.size(), 2U);
  const auto* scrim = std::get_if<RoundedRectCommand>(list.Commands().data());
  const auto* run = std::get_if<RoundedRectCommand>(&list.Commands()[1]);
  ASSERT_NE(scrim, nullptr);
  ASSERT_NE(run, nullptr);
  EXPECT_GT(scrim->radius, 0.0F);
  EXPECT_FLOAT_EQ(run->fill.red, 1.0F);
  EXPECT_GT(run->rect.x, scrim->rect.x);
}

TEST_F(ComposeTest, ViewerBackgroundPreferencesOverrideAuthoredBackgrounds) {
  auto cue = CaptionCue("Boxed");
  cue.runs[0].has_background_color = true;
  cue.runs[0].background_argb = 0xFF336699U;
  penumbra::CaptionPreferences preferences;
  preferences.background_opacity = 0.5;
  const DrawList list = RunCaptions({cue}, 500000, Size{480, 270}, preferences,
                                    Rect{0, 0, 480, 270});
  EXPECT_EQ(CaptionBoxes(list).size(), 1U);
}

TEST(StatisticsPlacementTest, TheCodeOnlyMovesWhenItHasLessThanTenPixels) {
  EXPECT_EQ(StatisticsCodeLift(135, 32, std::nullopt), 0);
  EXPECT_EQ(StatisticsCodeLift(135, 32, 93.5F), 0);
  EXPECT_EQ(StatisticsCodeLift(135, 32, 92.5F), 21.25F);
  EXPECT_EQ(StatisticsCodeLift(135, 50, 93.5F), 20.75F);
  EXPECT_EQ(StatisticsCodeLift(540, 58, 450), 0);
  EXPECT_EQ(StatisticsCodeLift(587, 290, 438), 74.5F);
}

TEST_F(ComposeTest, TheSkipCircleStaysAroundItsNumberWhileItTurns) {
  constexpr Point kCircle{12.0F / 24, 13.3F / 24};
  const SkipShapes shapes = BuildSkipShapes();
  for (const umbra::ui::CentrePlay kind :
       {umbra::ui::CentrePlay::kBare, umbra::ui::CentrePlay::kDisc}) {
    configure_ = [kind](umbra::ui::UiConfig& config) {
      config.skip_feedback = umbra::ui::SkipFeedback::kArrow;
      config.centre_play = kind;
    };
    layout_ = Compute(testing::Playing, Size{960, 540});
    for (const bool backwards : {false, true}) {
      std::optional<Point> middle;
      for (const float beat : {0.0F, 0.25F, 0.5F, 1.0F}) {
        SCOPED_TRACE(beat);
        FrameInput input;
        input.view_model = snapshot_.get();
        input.layout = &layout_;
        input.style = &style_;
        input.shaper = &Shaper();
        input.catalogue = &catalogue_;
        input.chrome_alpha = 1;
        input.skip = SkipFrame{.backwards = backwards,
                               .seconds = 10,
                               .arrival = 1,
                               .alpha = 1,
                               .beat = beat};
        input.skip_shapes = &shapes;
        const DrawList list = Compose(input);
        std::vector<Affine> motions;
        int circles = 0;
        for (const DrawCommand& command : list.Commands()) {
          if (const auto* push = std::get_if<PushMotionCommand>(&command)) {
            motions.push_back(push->transform);
          } else if (std::holds_alternative<PopMotionCommand>(command)) {
            motions.pop_back();
          } else if (const auto* icon = std::get_if<IconCommand>(&command);
                     icon != nullptr && icon->shape != nullptr &&
                     icon->shape == shapes.For(0, backwards).ring) {
            ++circles;
            ASSERT_FALSE(motions.empty());
            const Point at = motions.back().Apply(
                Point{icon->rect.x + (icon->rect.width * kCircle.x),
                      icon->rect.y + (icon->rect.height * kCircle.y)});
            if (!middle.has_value()) {
              middle = at;
              EXPECT_NEAR(at.x, 960 * (backwards ? 0.2F : 0.8F), 0.01F);
            }
            EXPECT_NEAR(at.x, middle->x, 0.01F);
            EXPECT_NEAR(at.y, middle->y, 0.01F);
            if (beat == 1) {
              const auto degrees =
                  std::atan2(motions.back().b, motions.back().a) * 180 /
                  std::numbers::pi_v<float>;
              EXPECT_NEAR(degrees, backwards ? -48 : 48, 0.01F);
            }
          }
        }
        EXPECT_EQ(circles, 1);
      }
    }
  }
}

TEST_F(ComposeTest, SkipsTransparentAuthoredBackgrounds) {
  auto cue = CaptionCue("Clear");
  cue.runs[0].has_background_color = true;
  cue.runs[0].background_argb = 0U;
  const DrawList list = Captions({cue}, 500000);
  EXPECT_TRUE(CaptionBoxes(list).empty());
}

umbra::player::TextCue RegionCue(std::string text) {
  auto cue = CaptionCue(std::move(text));
  cue.region = "r";
  cue.has_region_box = true;
  cue.region_x_percent = 10;
  cue.region_y_percent = 20;
  cue.region_width_percent = 50;
  cue.region_height_percent = 25;
  cue.has_region_background = true;
  cue.region_background_argb = 0xFF336699U;
  return cue;
}

umbra::player::TextCue FlowCue(std::string text, double start,
                               umbra::player::CueRegionMode mode) {
  auto cue = CaptionCue(std::move(text));
  cue.start_time = start;
  cue.end_time = 10;
  cue.region = "flow";
  cue.has_region_box = true;
  cue.region_x_percent = 20;
  cue.region_y_percent = 50;
  cue.region_width_percent = 40;
  cue.region_height_percent = 30;
  cue.region_mode = mode;
  return cue;
}

std::vector<Rect> ClipRects(const DrawList& list) {
  std::vector<Rect> clips;
  for (const DrawCommand& command : list.Commands()) {
    if (const auto* clip = std::get_if<PushClipCommand>(&command)) {
      clips.push_back(clip->rect);
    }
  }
  return clips;
}

TEST_F(ComposeTest, StackedRegionCuesFillTheRegionWidthFromTheBottomUp) {
  const auto mode = umbra::player::CueRegionMode::kStacked;
  const DrawList list = Captions(
      {FlowCue("First", 0, mode), FlowCue("Second", 1, mode)}, 2000000);
  const auto clips = ClipRects(list);
  const auto boxes = CaptionBoxes(list);
  ASSERT_EQ(boxes.size(), 2U);
  ASSERT_EQ(clips.size(), 6U);
  const Rect region = clips[0];
  EXPECT_TRUE(std::ranges::all_of(
      clips, [&region](const Rect& clip) { return clip == region; }));
  EXPECT_FLOAT_EQ(region.width / 480, 0.4F);
  EXPECT_FLOAT_EQ(region.height / 270, 0.3F);
  EXPECT_FLOAT_EQ(boxes[0].x, region.x);
  EXPECT_FLOAT_EQ(boxes[0].width, region.width);
  EXPECT_FLOAT_EQ(boxes[1].width, region.width);
  EXPECT_FLOAT_EQ(boxes[1].Bottom(), region.Bottom());
  EXPECT_FLOAT_EQ(boxes[0].Bottom(), boxes[1].y);
}

TEST_F(ComposeTest, RegionCuesStackInStartOrderWhateverTheirInputOrder) {
  const auto mode = umbra::player::CueRegionMode::kStacked;
  const DrawList list = Captions(
      {FlowCue("Second", 1, mode), FlowCue("First", 0, mode)}, 2000000);
  const auto boxes = CaptionBoxes(list);
  ASSERT_EQ(boxes.size(), 2U);
  EXPECT_FLOAT_EQ(boxes[0].Bottom(), ClipRects(list).front().Bottom());
  EXPECT_FLOAT_EQ(boxes[1].Bottom(), boxes[0].y);
}

TEST_F(ComposeTest, ScrollUpRegionRaisesOlderCuesOverTheTransition) {
  const auto mode = umbra::player::CueRegionMode::kScrollUp;
  const std::vector<umbra::player::TextCue> cues = {FlowCue("First", 0, mode),
                                                    FlowCue("Second", 1, mode)};
  const auto settled = CaptionBoxes(Captions(cues, 2000000));
  const auto start = CaptionBoxes(Captions(cues, 1000000));
  const auto middle = CaptionBoxes(Captions(cues, 1216500));
  ASSERT_EQ(settled.size(), 2U);
  ASSERT_EQ(start.size(), 2U);
  ASSERT_EQ(middle.size(), 2U);
  const float height = settled[1].height;
  EXPECT_FLOAT_EQ(start[1].y, settled[1].y);
  EXPECT_FLOAT_EQ(start[0].y, settled[0].y + height);
  EXPECT_NEAR(middle[0].y, settled[0].y + (height / 2), 0.01F);
  EXPECT_FLOAT_EQ(middle[1].y, settled[1].y);
}

TEST_F(ComposeTest, StackedRegionDoesNotAnimateAndClipsOverflow) {
  const auto mode = umbra::player::CueRegionMode::kStacked;
  const std::vector<umbra::player::TextCue> cues(8, FlowCue("Line", 0, mode));
  const DrawList early = Captions(cues, 100000);
  const DrawList later = Captions(cues, 3000000);
  const auto early_boxes = CaptionBoxes(early);
  const auto later_boxes = CaptionBoxes(later);
  ASSERT_EQ(early_boxes.size(), 8U);
  EXPECT_EQ(early_boxes, later_boxes);
  const Rect region = ClipRects(early).front();
  EXPECT_LT(early_boxes.front().y, region.y);
}

TEST_F(ComposeTest, PlacedRegionCuesKeepTheirOwnPlacement) {
  auto cue = FlowCue("Placed", 0, umbra::player::CueRegionMode::kPlaced);
  const DrawList list = Captions({cue}, 500000);
  EXPECT_TRUE(ClipRects(list).empty());
}

TEST_F(ComposeTest, PaintsTheRegionBackgroundBeneathTheCaption) {
  const DrawList list = Captions({RegionCue("Region")}, 500000);
  const auto* fill = std::get_if<RoundedRectCommand>(list.Commands().data());
  ASSERT_NE(fill, nullptr);
  EXPECT_FLOAT_EQ(fill->rect.x, 48.0F);
  EXPECT_FLOAT_EQ(fill->rect.y, 54.0F);
  EXPECT_FLOAT_EQ(fill->rect.width, 240.0F);
  EXPECT_FLOAT_EQ(fill->rect.height, 67.5F);
  EXPECT_FLOAT_EQ(fill->radius, 0.0F);
  EXPECT_NEAR(fill->fill.red, 0x33 / 255.0F, 0.001F);
  EXPECT_NEAR(fill->fill.blue, 0x99 / 255.0F, 0.001F);
  EXPECT_FLOAT_EQ(fill->fill.alpha, 1.0F);
}

TEST_F(ComposeTest, PaintsOneBackgroundForEveryCueInARegion) {
  auto first = RegionCue("First");
  first.region_background_argb = 0x80336699U;
  auto second = RegionCue("Second");
  second.region_background_argb = 0x80336699U;
  const DrawList list = Captions({first, second}, 500000);
  int fills = 0;
  for (const Rect& box : CaptionBoxes(list)) {
    fills += box.width == 240.0F && box.height == 67.5F ? 1 : 0;
  }
  EXPECT_EQ(fills, 1);
}

TEST_F(ComposeTest, PaintsTheBackgroundOfEachTrackThatNamesTheSameRegion) {
  auto first = RegionCue("First");
  auto second = RegionCue("Second");
  second.region_x_percent = 40;
  second.region_background_argb = 0xFF996633U;
  const DrawList list = Captions({first, second}, 500000);
  int fills = 0;
  for (const Rect& box : CaptionBoxes(list)) {
    fills += box.width == 240.0F && box.height == 67.5F ? 1 : 0;
  }
  EXPECT_EQ(fills, 2);
}

TEST_F(ComposeTest, LetsTheViewerWindowPreferenceReplaceTheRegionBackground) {
  penumbra::CaptionPreferences preferences;
  preferences.window_opacity = 0.25;
  const DrawList list =
      RunCaptions({RegionCue("Region")}, 500000, Size{480, 270}, preferences);
  const auto* fill = std::get_if<RoundedRectCommand>(list.Commands().data());
  ASSERT_NE(fill, nullptr);
  EXPECT_FLOAT_EQ(fill->rect.width, 240.0F);
  EXPECT_NEAR(fill->fill.alpha, 0.25F, 0.001F);
}

TEST_F(ComposeTest, SkipsRegionBackgroundsWithoutARegionRectangle) {
  auto cue = RegionCue("Region");
  cue.has_region_box = false;
  EXPECT_TRUE(CaptionBoxes(Captions({cue}, 500000)).size() <= 1U);
  auto clear = RegionCue("Region");
  clear.has_region_background = false;
  const auto boxes = CaptionBoxes(Captions({clear}, 500000));
  for (const Rect& box : boxes) {
    EXPECT_NE(box.width, 240.0F);
  }
}

TEST_F(ComposeTest, KeepsTheRegionBackgroundWithItsCueWhenTheControlsMoveIt) {
  auto cue = RegionCue("Region");
  cue.region_y_percent = 75;
  cue.snap_to_lines = false;
  cue.line_auto = false;
  cue.line = 95;
  cue.line_alignment = "end";
  const Rect video{0, 0, 480, 270};
  const auto quiet = RunCaptions({cue}, 500000, Size{480, 270}, {}, video, 0);
  CaptionLayoutOptions layout;
  layout.avoid_controls = true;
  const auto busy =
      RunCaptions({cue}, 500000, Size{480, 270}, {}, video, 1.0F, layout);
  const auto* quiet_fill =
      std::get_if<RoundedRectCommand>(quiet.Commands().data());
  const auto* busy_fill =
      std::get_if<RoundedRectCommand>(busy.Commands().data());
  ASSERT_NE(quiet_fill, nullptr);
  ASSERT_NE(busy_fill, nullptr);
  const auto quiet_boxes = CaptionBoxes(quiet);
  const auto busy_boxes = CaptionBoxes(busy);
  ASSERT_GE(quiet_boxes.size(), 2U);
  ASSERT_GE(busy_boxes.size(), 2U);
  EXPECT_LT(busy_boxes[1].y, quiet_boxes[1].y);
  EXPECT_FLOAT_EQ(busy_fill->rect.y - quiet_fill->rect.y,
                  busy_boxes[1].y - quiet_boxes[1].y);
}

float CaptionBoxHeight(const DrawList& list) {
  const auto boxes = CaptionBoxes(list);
  return boxes.empty() ? 0.0F : boxes.front().height;
}

TEST_F(ComposeTest, SpacesLinesByTheAuthoredLineHeight) {
  auto cue = CaptionCue("One\nTwo");
  cue.font_size_basis_height = 100.0;
  const Rect video{0, 0, 480, 200};
  cue.line_height = 10.0;
  const float short_pitch =
      CaptionBoxHeight(RunCaptions({cue}, 500000, Size{480, 270}, {}, video));
  cue.line_height = 20.0;
  const float long_pitch =
      CaptionBoxHeight(RunCaptions({cue}, 500000, Size{480, 270}, {}, video));
  EXPECT_FLOAT_EQ(long_pitch - short_pitch, 40.0F);
  cue.font_size_basis_height = 0.0;
  const float ignored =
      CaptionBoxHeight(RunCaptions({cue}, 500000, Size{480, 270}, {}, video));
  cue.line_height = 0.0;
  EXPECT_FLOAT_EQ(ignored, CaptionBoxHeight(RunCaptions(
                               {cue}, 500000, Size{480, 270}, {}, video)));
}

TEST_F(ComposeTest, UnderlineClearanceDoesNotWidenTheAuthoredLineHeight) {
  auto cue = CaptionCue("One\nTwo");
  cue.font_size_basis_height = 100.0;
  cue.line_height = 10.0;
  const Rect video{0, 0, 480, 200};
  const float plain =
      CaptionBoxHeight(RunCaptions({cue}, 500000, Size{480, 270}, {}, video));
  cue.runs[0].underline = true;
  EXPECT_FLOAT_EQ(
      CaptionBoxHeight(RunCaptions({cue}, 500000, Size{480, 270}, {}, video)),
      plain);
}

std::vector<GlyphCommand> GlyphCommands(const DrawList& list) {
  std::vector<GlyphCommand> glyphs;
  for (const DrawCommand& command : list.Commands()) {
    if (const auto* glyph = std::get_if<GlyphCommand>(&command)) {
      glyphs.push_back(*glyph);
    }
  }
  return glyphs;
}

umbra::player::TextCue VerticalCue(std::string text, bool growing_right) {
  auto cue = CaptionCue(std::move(text));
  cue.vertical = true;
  cue.vertical_growing_right = growing_right;
  return cue;
}

TEST_F(ComposeTest, VerticalImscExtentSetsTheInlineExtent) {
  auto document = umbra::text::ParseTtml(
      "<tt><head><layout><region xml:id='r' tts:origin='5% 5%' "
      "tts:extent='90% 5%' tts:writingMode='tbrl'/></layout></head>"
      "<body region='r'><p dur='1s'>Several words fit on one line</p>"
      "</body></tt>");
  ASSERT_TRUE(document.ok()) << document.status();
  auto& cues = document->text_cues;
  ASSERT_EQ(cues.size(), 1U);
  ASSERT_TRUE(cues.front().vertical);
  ASSERT_DOUBLE_EQ(cues.front().size, 5.0);
  const auto actual = CaptionBoxes(Captions(cues, 500000));
  cues.front().size = 100;
  const auto baseline = CaptionBoxes(Captions(cues, 500000));
  ASSERT_EQ(actual.size(), 1U);
  ASSERT_EQ(baseline.size(), 1U);
  EXPECT_LT(actual.front().height, baseline.front().height);
  EXPECT_LE(actual.front().height, (270.0F * 0.05F) + 0.01F);
}

TEST_F(ComposeTest, VerticalWebVttSizeSetsTheDesktopWrapHeight) {
  auto narrow = VerticalCue("Several words fit on one line", false);
  narrow.size = 20;
  auto full = narrow;
  full.size = 100;
  const auto narrow_boxes = CaptionBoxes(Captions({narrow}, 500000));
  const auto full_boxes = CaptionBoxes(Captions({full}, 500000));
  ASSERT_EQ(narrow_boxes.size(), 1U);
  ASSERT_EQ(full_boxes.size(), 1U);
  EXPECT_LT(narrow_boxes.front().height, full_boxes.front().height);
  EXPECT_GT(narrow_boxes.front().width, full_boxes.front().width);
}

TEST_F(ComposeTest, VerticalLatinTextRunsDownTheColumnSideways) {
  const auto glyphs =
      GlyphCommands(Captions({VerticalCue("abc", false)}, 500000));
  ASSERT_EQ(glyphs.size(), 3U);
  for (std::size_t index = 0; index < glyphs.size(); ++index) {
    EXPECT_TRUE(glyphs[index].style.sideways);
    EXPECT_FLOAT_EQ(glyphs[index].origin.x, glyphs.front().origin.x);
    if (index > 0) {
      EXPECT_GT(glyphs[index].origin.y, glyphs[index - 1].origin.y);
    }
  }
}

TEST_F(ComposeTest, HorizontalCuesNeverUseSidewaysGlyphs) {
  for (const GlyphCommand& glyph :
       GlyphCommands(Captions({CaptionCue("abc")}, 500000))) {
    EXPECT_FALSE(glyph.style.sideways);
  }
}

TEST_F(ComposeTest, VerticalCjkTextIsUprightAndAdvancesDownTheColumn) {
  const auto glyphs = GlyphCommands(Captions(
      {VerticalCue("\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E", false)}, 500000));
  ASSERT_EQ(glyphs.size(), 3U);
  const float pitch = glyphs[1].origin.y - glyphs[0].origin.y;
  EXPECT_GT(pitch, 0.0F);
  for (std::size_t index = 0; index < glyphs.size(); ++index) {
    EXPECT_FALSE(glyphs[index].style.sideways);
    EXPECT_FLOAT_EQ(glyphs[index].origin.x, glyphs.front().origin.x);
  }
  EXPECT_NEAR(glyphs[2].origin.y - glyphs[1].origin.y, pitch, 0.001F);
}

TEST_F(ComposeTest, VerticalMixedTextSwitchesOrientationPerRun) {
  const auto glyphs = GlyphCommands(Captions({VerticalCue("a\xE6\x97\xA5"
                                                          "b",
                                                          false)},
                                             500000));
  ASSERT_EQ(glyphs.size(), 3U);
  EXPECT_TRUE(glyphs[0].style.sideways);
  EXPECT_FALSE(glyphs[1].style.sideways);
  EXPECT_TRUE(glyphs[2].style.sideways);
  EXPECT_GT(glyphs[1].origin.y, glyphs[0].origin.y);
  EXPECT_GT(glyphs[2].origin.y, glyphs[1].origin.y);
}

TEST_F(ComposeTest, VerticalRightToLeftCuesStackColumnsFromTheRight) {
  auto cue = VerticalCue("a\nb", false);
  cue.alignment = "start";
  const auto glyphs = GlyphCommands(Captions({cue}, 500000));
  ASSERT_EQ(glyphs.size(), 2U);
  EXPECT_GT(glyphs[0].origin.x, glyphs[1].origin.x);
  EXPECT_FLOAT_EQ(glyphs[0].origin.y, glyphs[1].origin.y);
}

TEST_F(ComposeTest, VerticalLeftToRightCuesStackColumnsFromTheLeft) {
  const auto glyphs =
      GlyphCommands(Captions({VerticalCue("a\nb", true)}, 500000));
  ASSERT_EQ(glyphs.size(), 2U);
  EXPECT_LT(glyphs[0].origin.x, glyphs[1].origin.x);
}

TEST_F(ComposeTest, VerticalBoxIsAsTallAsTheColumnAndAsWideAsTheColumns) {
  const auto one =
      CaptionBoxes(Captions({VerticalCue("abcdef", false)}, 500000));
  const auto two =
      CaptionBoxes(Captions({VerticalCue("abcdef\nabcdef", false)}, 500000));
  ASSERT_EQ(one.size(), 1U);
  ASSERT_EQ(two.size(), 1U);
  EXPECT_GT(one.front().height, one.front().width);
  EXPECT_FLOAT_EQ(two.front().height, one.front().height);
  EXPECT_GT(two.front().width, one.front().width);
}

TEST_F(ComposeTest, VerticalUnderlineIsAThinBarAlongTheRun) {
  auto cue = VerticalCue("abc", false);
  cue.runs[0].underline = true;
  const DrawList list = Captions({cue}, 500000);
  const auto plain =
      CaptionBoxes(Captions({VerticalCue("abc", false)}, 500000));
  const auto boxes = CaptionBoxes(list);
  ASSERT_EQ(boxes.size(), plain.size() + 1);
  const Rect& bar = boxes.back();
  EXPECT_GT(bar.height, bar.width * 3);
  EXPECT_FLOAT_EQ(boxes.front().height, plain.front().height);
}

TEST_F(ComposeTest, VerticalRunBackgroundsCoverTheRunAlongTheColumn) {
  auto cue = VerticalCue("abc", false);
  cue.runs[0].has_background_color = true;
  cue.runs[0].background_argb = 0xFF204060;
  const auto boxes = CaptionBoxes(Captions({cue}, 500000));
  ASSERT_FALSE(boxes.empty());
  EXPECT_GT(boxes.back().height, boxes.back().width);
}

std::vector<RoundedRectCommand> MarkCommands(const DrawList& list,
                                             const Rect& text_box) {
  std::vector<RoundedRectCommand> marks;
  for (const DrawCommand& command : list.Commands()) {
    if (const auto* box = std::get_if<RoundedRectCommand>(&command);
        box != nullptr && box->rect.width < text_box.width &&
        box->rect.height < text_box.height && box->radius > 0) {
      marks.push_back(*box);
    }
  }
  return marks;
}

umbra::player::TextCue MarkedCue(
    umbra::player::TextCue cue, umbra::player::TextEmphasisPosition position,
    umbra::player::TextEmphasisStyle style =
        umbra::player::TextEmphasisStyle::kFilled,
    umbra::player::TextEmphasisSymbol symbol =
        umbra::player::TextEmphasisSymbol::kCircle) {
  for (auto& run : cue.runs) {
    run.emphasis.style = style;
    run.emphasis.symbol = symbol;
    run.emphasis.position = position;
  }
  return cue;
}

Point CentreOf(const Rect& rect) {
  return Point{rect.x + (rect.width / 2), rect.y + (rect.height / 2)};
}

TEST_F(ComposeTest, EmphasisMarksSitAboveEachMarkableCharacter) {
  using umbra::player::TextEmphasisPosition;
  const auto plain = CaptionBoxes(Captions({CaptionCue("ab, c")}, 500000));
  const DrawList list = Captions(
      {MarkedCue(CaptionCue("ab, c"), TextEmphasisPosition::kBefore)}, 500000);
  const auto boxes = CaptionBoxes(list);
  ASSERT_FALSE(plain.empty());
  ASSERT_FALSE(boxes.empty());
  EXPECT_GT(boxes.front().height, plain.front().height);
  const auto marks = MarkCommands(list, boxes.front());
  ASSERT_EQ(marks.size(), 3U);
  const auto glyphs = GlyphCommands(list);
  ASSERT_EQ(glyphs.size(), 5U);
  for (std::size_t index = 0; index < marks.size(); ++index) {
    EXPECT_FLOAT_EQ(marks[index].rect.width, marks[index].rect.height);
    EXPECT_FLOAT_EQ(marks[index].radius, marks[index].rect.width / 2);
    EXPECT_EQ(marks[index].border_width, 0.0F);
    EXPECT_LT(CentreOf(marks[index].rect).y, glyphs.front().origin.y);
    if (index > 0) {
      EXPECT_GT(marks[index].rect.x, marks[index - 1].rect.x);
    }
  }
  EXPECT_GT(CentreOf(marks[0].rect).x, glyphs[0].origin.x);
  EXPECT_LT(CentreOf(marks[0].rect).x, glyphs[1].origin.x);
  EXPECT_GT(CentreOf(marks[2].rect).x, glyphs[4].origin.x);
}

TEST_F(ComposeTest, AfterEmphasisMarksSitBelowTheBaseline) {
  using umbra::player::TextEmphasisPosition;
  const DrawList list = Captions(
      {MarkedCue(CaptionCue("ab"), TextEmphasisPosition::kAfter)}, 500000);
  const auto marks = MarkCommands(list, CaptionBoxes(list).front());
  const auto glyphs = GlyphCommands(list);
  ASSERT_EQ(marks.size(), 2U);
  ASSERT_EQ(glyphs.size(), 2U);
  for (const auto& mark : marks) {
    EXPECT_GT(mark.rect.y, glyphs.front().origin.y);
  }
}

TEST_F(ComposeTest, OutsideEmphasisMarksMoveBelowAfterTheFirstLine) {
  using umbra::player::TextEmphasisPosition;
  const DrawList list = Captions(
      {MarkedCue(CaptionCue("a\nb"), TextEmphasisPosition::kOutside)}, 500000);
  const auto marks = MarkCommands(list, CaptionBoxes(list).front());
  const auto glyphs = GlyphCommands(list);
  ASSERT_EQ(marks.size(), 2U);
  ASSERT_EQ(glyphs.size(), 2U);
  EXPECT_LT(CentreOf(marks[0].rect).y, glyphs[0].origin.y);
  EXPECT_GT(CentreOf(marks[1].rect).y, glyphs[1].origin.y);
  EXPECT_LT(CentreOf(marks[0].rect).y, CentreOf(marks[1].rect).y);
}

TEST_F(ComposeTest, VerticalEmphasisMarksSitBesideTheColumnByWritingMode) {
  using umbra::player::TextEmphasisPosition;
  for (const bool growing_right : {false, true}) {
    const DrawList list = Captions(
        {MarkedCue(VerticalCue("\xE6\x97\xA5\xE6\x9C\xAC", growing_right),
                   TextEmphasisPosition::kBefore)},
        500000);
    const auto marks = MarkCommands(list, CaptionBoxes(list).front());
    const auto glyphs = GlyphCommands(list);
    ASSERT_EQ(marks.size(), 2U) << growing_right;
    ASSERT_EQ(glyphs.size(), 2U) << growing_right;
    for (const auto& mark : marks) {
      if (growing_right) {
        EXPECT_LT(CentreOf(mark.rect).x, glyphs.front().origin.x);
      } else {
        EXPECT_GT(mark.rect.x, glyphs.front().origin.x);
      }
    }
    EXPECT_GT(CentreOf(marks[1].rect).y, CentreOf(marks[0].rect).y);
  }
}

TEST_F(ComposeTest, OpenMarksAreStrokedAndAutoMarksAreSesameInVerticalText) {
  using umbra::player::TextEmphasisPosition;
  using umbra::player::TextEmphasisStyle;
  using umbra::player::TextEmphasisSymbol;
  const DrawList open =
      Captions({MarkedCue(CaptionCue("a"), TextEmphasisPosition::kBefore,
                          TextEmphasisStyle::kOpen, TextEmphasisSymbol::kDot)},
               500000);
  const auto open_marks = MarkCommands(open, CaptionBoxes(open).front());
  ASSERT_EQ(open_marks.size(), 1U);
  EXPECT_GT(open_marks.front().border_width, 0.0F);
  EXPECT_EQ(open_marks.front().fill.alpha, 0.0F);
  const DrawList sesame = Captions(
      {MarkedCue(VerticalCue("\xE6\x97\xA5", false),
                 TextEmphasisPosition::kBefore, TextEmphasisStyle::kAuto)},
      500000);
  const auto sesame_marks = MarkCommands(sesame, CaptionBoxes(sesame).front());
  ASSERT_EQ(sesame_marks.size(), 1U);
  EXPECT_GT(sesame_marks.front().rect.height, sesame_marks.front().rect.width);
  EXPECT_TRUE(std::ranges::any_of(sesame.Commands(), [](const auto& command) {
    const auto* motion = std::get_if<PushMotionCommand>(&command);
    return motion != nullptr && motion->transform.b != 0;
  }));
}

TEST_F(ComposeTest, EmphasisMarksTakeTheAuthoredColourOrTheTextColour) {
  using umbra::player::TextEmphasisPosition;
  auto cue = MarkedCue(CaptionCue("a"), TextEmphasisPosition::kBefore);
  cue.runs[0].has_foreground_color = true;
  cue.runs[0].foreground_argb = 0xFF00FF00;
  const DrawList text = Captions({cue}, 500000);
  const auto text_marks = MarkCommands(text, CaptionBoxes(text).front());
  ASSERT_EQ(text_marks.size(), 1U);
  EXPECT_EQ(text_marks.front().fill, GlyphCommands(text).back().color);
  cue.runs[0].emphasis.has_color = true;
  cue.runs[0].emphasis.color_argb = 0x80FF0000;
  const DrawList authored = Captions({cue}, 500000);
  const auto authored_marks =
      MarkCommands(authored, CaptionBoxes(authored).front());
  ASSERT_EQ(authored_marks.size(), 1U);
  EXPECT_FLOAT_EQ(authored_marks.front().fill.red, 1.0F);
  EXPECT_FLOAT_EQ(authored_marks.front().fill.green, 0.0F);
  EXPECT_NEAR(authored_marks.front().fill.alpha, 128.0F / 255.0F, 0.001F);
}

TEST_F(ComposeTest, ShearedCuesSlantAlongTheirInlineDirection) {
  const auto skews = [](const DrawList& list) {
    std::vector<Affine> found;
    int depth = 0;
    for (const DrawCommand& command : list.Commands()) {
      if (const auto* motion = std::get_if<PushMotionCommand>(&command)) {
        found.push_back(motion->transform);
        ++depth;
      } else if (std::holds_alternative<PopMotionCommand>(command)) {
        --depth;
      }
    }
    EXPECT_EQ(depth, 0);
    return found;
  };
  EXPECT_TRUE(skews(Captions({CaptionCue("abc")}, 500000)).empty());
  auto horizontal = CaptionCue("abc");
  horizontal.shear_percent = 20;
  const auto across = skews(Captions({horizontal}, 500000));
  ASSERT_FALSE(across.empty());
  for (const Affine& skew : across) {
    EXPECT_NEAR(skew.c, std::tan(-18.0 * std::numbers::pi / 180.0), 0.0001);
    EXPECT_EQ(skew.b, 0.0F);
  }
  auto vertical = VerticalCue("abc", false);
  vertical.shear_percent = -50;
  const auto down = skews(Captions({vertical}, 500000));
  ASSERT_FALSE(down.empty());
  for (const Affine& skew : down) {
    EXPECT_NEAR(skew.b, std::tan(45.0 * std::numbers::pi / 180.0), 0.0001);
    EXPECT_EQ(skew.c, 0.0F);
  }
}

TEST_F(ComposeTest, ExplicitFamilyPreferenceOverridesTheAttachedAuthorFont) {
  const CaptionFonts fonts(InterAttachment());
  auto cue = CaptionCue("A");
  cue.ass_placement = umbra::player::AssCuePlacement::kAligned;
  cue.runs.front().font_family = "Inter";
  penumbra::CaptionPreferences preferences;
  const auto render = [&] {
    return RunCaptions({cue}, 500000, Size{480, 270}, preferences, {}, 0, {},
                       &fonts);
  };
  const auto attached = render();
  ASSERT_EQ(attached.Size(), 2U);
  EXPECT_NE(std::get<GlyphCommand>(attached.Commands().back()).face_id, 0U);
  preferences.font_family = penumbra::CaptionFontFamily::kMonospaceSans;
  const auto preferred = render();
  ASSERT_EQ(preferred.Size(), 2U);
  EXPECT_EQ(std::get<GlyphCommand>(preferred.Commands().back()).face_id, 0U);
}

TEST_F(ComposeTest,
       PausedFramesDistinguishFontSnapshotsWithEqualGlyphCommands) {
  const CaptionFonts first(InterAttachment());
  const CaptionFonts replacement(InterAttachment());
  auto cue = CaptionCue("A");
  cue.ass_placement = umbra::player::AssCuePlacement::kAligned;
  cue.runs.front().font_family = "Inter";
  const auto frame = [&](const CaptionFonts& fonts) {
    return RunCaptions({cue}, 500000, Size{480, 270}, {}, {}, 0, {}, &fonts);
  };
  const auto original = frame(first);
  const auto next = frame(replacement);
  ASSERT_EQ(original.Commands(), next.Commands());
  ASSERT_NE(std::get<GlyphCommand>(original.Commands().back()).face_id, 0U);
  EXPECT_NE(original, next);
  EXPECT_EQ(next, frame(replacement));
}

TEST_F(ComposeTest, DrawsAuthoredGenericFamiliesUnlessTheViewerChooses) {
  using penumbra::CaptionFontFamily;
  using penumbra::GenericFontFamily;
  const auto fixture = testing::FixtureSystemFont(
      std::string(LUX_UI_CAPTION_FIXTURE_DIR) + "/noto_sans_mono_subset.ttf",
      "NotoSansMono-Regular");
  const auto provider = std::make_shared<testing::FakeSystemFonts>(
      std::vector<penumbra::SystemFont>{},
      testing::FakeSystemFonts::GenericFonts{
          {GenericFontFamily::kMonospace, {fixture}},
          {GenericFontFamily::kSerif, {fixture}},
          {GenericFontFamily::kSansSerif, {fixture}}});
  const SystemFallback fallback(provider);
  system_fallback_ = &fallback;
  auto cue = CaptionCue("ab");
  cue.runs.front().font_family = "\"Courier New\", monospace";
  const auto face_of = [this, &cue](std::optional<CaptionFontFamily> family) {
    penumbra::CaptionPreferences preferences;
    preferences.font_family = family;
    const auto glyphs =
        GlyphCommands(RunCaptions({cue}, 500000, Size{480, 270}, preferences));
    return glyphs.empty() ? std::size_t{1} : glyphs.back().face_id;
  };

  const std::size_t monospace = face_of(std::nullopt);
  EXPECT_GE(monospace, kFirstFallbackFaceId);
  EXPECT_EQ(face_of(CaptionFontFamily::kMonospaceSans), monospace);
  EXPECT_EQ(face_of(CaptionFontFamily::kDefault), 0U);
  EXPECT_EQ(face_of(CaptionFontFamily::kCasual), 0U);
  EXPECT_GE(face_of(CaptionFontFamily::kProportionalSans),
            kFirstFallbackFaceId);

  cue.runs.front().font_family = "serif";
  EXPECT_EQ(face_of(CaptionFontFamily::kMonospaceSerif), monospace);
  EXPECT_EQ(provider->GenericRequests().size(), 2U);
  EXPECT_GE(face_of(std::nullopt), kFirstFallbackFaceId);
  const std::vector expected_requests{GenericFontFamily::kMonospace,
                                      GenericFontFamily::kSansSerif,
                                      GenericFontFamily::kSerif};
  EXPECT_EQ(provider->GenericRequests(), expected_requests);
  cue.ass_placement = umbra::player::AssCuePlacement::kAligned;
  EXPECT_EQ(face_of(std::nullopt), 0U);
  system_fallback_ = nullptr;
}

TEST_F(ComposeTest, ChecksAttachedRunLengthBeforeSplittingCaptionLines) {
  const CaptionFonts fonts(InterAttachment());
  auto cue = CaptionCue(std::string(2048, 'A') + '\n' + std::string(2048, 'B'));
  cue.ass_placement = umbra::player::AssCuePlacement::kAligned;
  cue.runs.front().font_family = "Inter";
  const auto list =
      RunCaptions({cue}, 500000, Size{480, 270}, {}, {}, 0, {}, &fonts);
  std::size_t glyphs = 0;
  for (const auto& command : list.Commands()) {
    if (const auto* glyph = std::get_if<GlyphCommand>(&command)) {
      ASSERT_EQ(glyph->face_id, 0U);
      ++glyphs;
    }
  }
  EXPECT_EQ(glyphs, 4096U);
}

std::shared_ptr<const umbra::player::BitmapCue> TestBitmap(
    std::uint32_t width, std::uint32_t height, bool has_region = false,
    double x = 0, double y = 0, double region_width = 100,
    double region_height = 100) {
  auto cue = std::make_shared<umbra::player::BitmapCue>();
  cue->id = 1;
  cue->start_time = 0;
  cue->end_time = 1;
  cue->width = width;
  cue->height = height;
  cue->rgba.assign(static_cast<std::size_t>(width) * height * 4, 200);
  cue->has_region = has_region;
  cue->region_x_percent = x;
  cue->region_y_percent = y;
  cue->region_width_percent = region_width;
  cue->region_height_percent = region_height;
  return cue;
}

std::vector<ImageCommand> ImagesOf(const DrawList& list) {
  std::vector<ImageCommand> images;
  for (const DrawCommand& command : list.Commands()) {
    if (const auto* image = std::get_if<ImageCommand>(&command)) {
      images.push_back(*image);
    }
  }
  return images;
}

TEST_F(ComposeTest, StretchesABitmapCueToFillItsRegion) {
  const std::vector<std::shared_ptr<const umbra::player::BitmapCue>> bitmaps = {
      TestBitmap(160, 48, true, 25, 62, 50, 20)};
  const DrawList list = RunBitmaps(bitmaps, 500000, Size{480, 270});
  const auto images = ImagesOf(list);
  ASSERT_EQ(images.size(), 1U);
  EXPECT_NEAR(images[0].rect.x, 120.0F, 0.01F);
  EXPECT_NEAR(images[0].rect.y, 167.4F, 0.01F);
  EXPECT_NEAR(images[0].rect.width, 240.0F, 0.01F);
  EXPECT_NEAR(images[0].rect.height, 54.0F, 0.01F);
  EXPECT_EQ(images[0].image, bitmaps[0]);
}

TEST_F(ComposeTest, PlacesABitmapRegionInTheRootFittedToItsAspectRatio) {
  auto cue = std::make_shared<umbra::player::BitmapCue>(
      *TestBitmap(160, 48, true, 25, 62, 50, 20));
  cue->root_aspect_ratio = 4.0 / 3.0;
  const std::vector<std::shared_ptr<const umbra::player::BitmapCue>> bitmaps = {
      cue};
  const auto images = ImagesOf(RunBitmaps(bitmaps, 500000, Size{480, 270}));
  ASSERT_EQ(images.size(), 1U);
  EXPECT_NEAR(images[0].rect.x, 150.0F, 0.01F);
  EXPECT_NEAR(images[0].rect.y, 167.4F, 0.01F);
  EXPECT_NEAR(images[0].rect.width, 180.0F, 0.01F);
  EXPECT_NEAR(images[0].rect.height, 54.0F, 0.01F);
}

TEST_F(ComposeTest, PlacesARegionlessBitmapCueAtTheBottomCentre) {
  const std::vector<std::shared_ptr<const umbra::player::BitmapCue>> bitmaps = {
      TestBitmap(160, 48)};
  const auto images = ImagesOf(RunBitmaps(bitmaps, 500000, Size{480, 270}));
  ASSERT_EQ(images.size(), 1U);
  EXPECT_NEAR(images[0].rect.x, 160.0F, 0.01F);
  EXPECT_NEAR(images[0].rect.y, 222.0F, 0.01F);
  EXPECT_NEAR(images[0].rect.width, 160.0F, 0.01F);
  EXPECT_NEAR(images[0].rect.height, 48.0F, 0.01F);
}

TEST_F(ComposeTest, ScalesAWideRegionlessBitmapCueDownToTheSafeArea) {
  const std::vector<std::shared_ptr<const umbra::player::BitmapCue>> bitmaps = {
      TestBitmap(1000, 100)};
  CaptionLayoutOptions layout;
  layout.safe_area_percent = 80;
  const auto images =
      ImagesOf(RunBitmaps(bitmaps, 500000, Size{480, 270}, Rect{}, 0, layout));
  ASSERT_EQ(images.size(), 1U);
  EXPECT_NEAR(images[0].rect.width, 384.0F, 0.01F);
  EXPECT_NEAR(images[0].rect.height, 38.4F, 0.01F);
  EXPECT_NEAR(images[0].rect.x, 48.0F, 0.01F);
  EXPECT_NEAR(images[0].rect.Bottom(), 270.0F - 27.0F, 0.01F);
}

TEST_F(ComposeTest, KeepsABitmapCueInsideTheSafeArea) {
  const std::vector<std::shared_ptr<const umbra::player::BitmapCue>> bitmaps = {
      TestBitmap(100, 50, true, 90, 92, 10, 8)};
  CaptionLayoutOptions layout;
  layout.safe_area_percent = 80;
  const auto images =
      ImagesOf(RunBitmaps(bitmaps, 500000, Size{480, 270}, Rect{}, 0, layout));
  ASSERT_EQ(images.size(), 1U);
  EXPECT_LE(images[0].rect.Right(), 480.0F - 48.0F + 0.01F);
  EXPECT_LE(images[0].rect.Bottom(), 270.0F - 27.0F + 0.01F);
}

TEST_F(ComposeTest, LiftsABitmapCueAboveTheControlsWhileTheyAreVisible) {
  const std::vector<std::shared_ptr<const umbra::player::BitmapCue>> bitmaps = {
      TestBitmap(160, 48)};
  const auto hidden = ImagesOf(RunBitmaps(bitmaps, 500000, Size{480, 270}));
  const auto shown =
      ImagesOf(RunBitmaps(bitmaps, 500000, Size{480, 270}, Rect{}, 1.0F));
  ASSERT_EQ(hidden.size(), 1U);
  ASSERT_EQ(shown.size(), 1U);
  EXPECT_GT(hidden[0].rect.Bottom(), layout_.band.y);
  EXPECT_LE(shown[0].rect.Bottom(), layout_.band.y + 0.01F);
  CaptionLayoutOptions ignore;
  ignore.avoid_controls = false;
  const auto unavoided = ImagesOf(
      RunBitmaps(bitmaps, 500000, Size{480, 270}, Rect{}, 1.0F, ignore));
  ASSERT_EQ(unavoided.size(), 1U);
  EXPECT_NEAR(unavoided[0].rect.Bottom(), hidden[0].rect.Bottom(), 0.01F);
}

TEST_F(ComposeTest, PutsCaptionsAtTheHeightOfTheTheme) {
  const auto layout_for = [](std::int64_t captions_px) {
    return [captions_px](umbra::ui::UiConfig& config) {
      config.control_spacing =
          umbra::ui::ControlSpacing{.gap_px = 16,
                                    .button_gap_px = 20,
                                    .row_gap_px = 12,
                                    .side_px = 20,
                                    .bottom_px = 14,
                                    .captions_px = captions_px};
    };
  };
  theme_layout_ = testing::ExampleLayout("thread", "inline");
  configure_ = layout_for(72);
  const std::vector<std::shared_ptr<const umbra::player::BitmapCue>> bitmaps = {
      TestBitmap(160, 48)};
  const Size size{960, 540};
  const auto shown = ImagesOf(RunBitmaps(bitmaps, 500000, size, Rect{}, 1.0F));
  const auto hidden = ImagesOf(RunBitmaps(bitmaps, 500000, size));
  ASSERT_EQ(shown.size(), 1U);
  ASSERT_EQ(hidden.size(), 1U);
  EXPECT_NEAR(shown[0].rect.Bottom(), 540 - 72, 0.01F);
  EXPECT_NEAR(hidden[0].rect.Bottom(), 540 - 24, 0.01F);
}

TEST_F(ComposeTest, UsesTheVideoRectangleAsTheRegionContainer) {
  const std::vector<std::shared_ptr<const umbra::player::BitmapCue>> bitmaps = {
      TestBitmap(100, 50, true, 0, 0, 50, 50)};
  const auto images = ImagesOf(
      RunBitmaps(bitmaps, 500000, Size{480, 270}, Rect{40, 30, 400, 200}));
  ASSERT_EQ(images.size(), 1U);
  EXPECT_NEAR(images[0].rect.x, 40.0F, 0.01F);
  EXPECT_NEAR(images[0].rect.width, 200.0F, 0.01F);
  EXPECT_NEAR(images[0].rect.height, 100.0F, 0.01F);
}

TEST_F(ComposeTest, ClipsBitmapCuesToTheViewportAndDropsThemAfterTheyEnd) {
  const std::vector<std::shared_ptr<const umbra::player::BitmapCue>> bitmaps = {
      TestBitmap(160, 48, true, 80, 90, 40, 20)};
  const DrawList active = RunBitmaps(bitmaps, 500000, Size{480, 270});
  ASSERT_EQ(active.Size(), 3U);
  const auto* push = std::get_if<PushClipCommand>(&active.Commands().front());
  ASSERT_NE(push, nullptr);
  EXPECT_EQ(push->rect, (Rect{0, 0, 480, 270}));
  EXPECT_TRUE(std::holds_alternative<PopClipCommand>(active.Commands()[2]));
  EXPECT_TRUE(RunBitmaps(bitmaps, 1000000, Size{480, 270}).Empty());
  EXPECT_TRUE(RunBitmaps(bitmaps, -1, Size{480, 270}).Empty());
}

TEST_F(ComposeTest, HidesBitmapCuesWhenCaptionsAreDisabled) {
  const std::vector<std::shared_ptr<const umbra::player::BitmapCue>> bitmaps = {
      TestBitmap(160, 48)};
  penumbra::CaptionPreferences preferences;
  preferences.enabled = false;
  EXPECT_TRUE(
      RunBitmaps(bitmaps, 500000, Size{480, 270}, Rect{}, 0, {}, preferences)
          .Empty());
}

TEST_F(ComposeTest, SkipsBitmapCuesThatCannotBeDrawn) {
  const std::vector<std::shared_ptr<const umbra::player::BitmapCue>> bitmaps = {
      nullptr, TestBitmap(0, 0)};
  EXPECT_TRUE(RunBitmaps(bitmaps, 500000, Size{480, 270}).Empty());
}

TEST_F(ComposeTest, RendersParsedAssPositionAndFade) {
  const auto parsed = umbra::player::AssParser::Parse(
      "[Script Info]\nPlayResX: 480\nPlayResY: 270\n"
      "[Events]\nFormat: Start,End,Text\n"
      "Dialogue: 0:00:01.00,0:00:03.00,"
      "{\\pos(120,135)\\an5\\fad(1000,1000)}Hi\n");
  ASSERT_EQ(parsed.cues.size(), 1U);
  const DrawList half = Captions(parsed.cues, 1500000);
  ASSERT_GE(half.Size(), 2U);
  const auto* box = std::get_if<RoundedRectCommand>(half.Commands().data());
  const auto* glyph = std::get_if<GlyphCommand>(&half.Commands()[1]);
  ASSERT_NE(box, nullptr);
  ASSERT_NE(glyph, nullptr);
  EXPECT_NEAR(box->rect.Centre().x, 120.0F, 0.001F);
  EXPECT_NEAR(box->rect.Centre().y, 135.0F, 0.001F);
  EXPECT_NEAR(glyph->color.alpha, 0.5F, 0.001F);
  const DrawList full = Captions(parsed.cues, 2000000);
  const auto* full_box =
      std::get_if<RoundedRectCommand>(full.Commands().data());
  const auto* full_glyph = std::get_if<GlyphCommand>(&full.Commands()[1]);
  ASSERT_NE(full_box, nullptr);
  ASSERT_NE(full_glyph, nullptr);
  EXPECT_NEAR(box->fill.alpha * 2, full_box->fill.alpha, 0.001F);
  EXPECT_NEAR(full_glyph->color.alpha, 1.0F, 0.001F);
  EXPECT_EQ(Captions(parsed.cues, 2500000), half);
  const DrawList start = Captions(parsed.cues, 1000000);
  const auto* start_glyph = std::get_if<GlyphCommand>(&start.Commands()[1]);
  ASSERT_NE(start_glyph, nullptr);
  EXPECT_FLOAT_EQ(start_glyph->color.alpha, 0.0F);
  EXPECT_TRUE(Captions(parsed.cues, 3000000).Empty());
}

TEST_F(ComposeTest, OverlappingFadesMultiplyRunAlpha) {
  const auto parsed = umbra::player::AssParser::Parse(
      "[Events]\nFormat: Start,End,Text\n"
      "Dialogue: 0:00:00.00,0:00:02.00,{\\fad(2000,2000)}A\n");
  ASSERT_EQ(parsed.cues.size(), 1U);
  auto cues = parsed.cues;
  cues[0].runs[0].has_foreground_color = true;
  cues[0].runs[0].foreground_argb = 0x80FFFFFF;
  const DrawList result = Captions(cues, 500000);
  const auto* glyph = std::get_if<GlyphCommand>(&result.Commands()[1]);
  ASSERT_NE(glyph, nullptr);
  EXPECT_NEAR(glyph->color.alpha, (128.0F / 255.0F) * 0.25F, 0.001F);
}

TEST_F(ComposeTest, AssUnderlineStopsAtOverrideAndFollowsTextColourAndFade) {
  const auto parsed = umbra::player::AssParser::Parse(
      "[Events]\nFormat: Start,End,Text\n"
      "Dialogue: 0:00:00.00,0:00:02.00,"
      "{\\fad(1000,0)\\u1}A{\\u0}B\n");
  ASSERT_EQ(parsed.cues.size(), 1U);
  const DrawList list = Captions(parsed.cues, 500000);
  ASSERT_EQ(list.Size(), 4U);
  const auto* underline = std::get_if<RoundedRectCommand>(&list.Commands()[1]);
  const auto* first = std::get_if<GlyphCommand>(&list.Commands()[2]);
  const auto* second = std::get_if<GlyphCommand>(&list.Commands()[3]);
  ASSERT_NE(underline, nullptr);
  ASSERT_NE(first, nullptr);
  ASSERT_NE(second, nullptr);
  EXPECT_GT(underline->rect.y, first->origin.y);
  EXPECT_GT(underline->rect.height, 0);
  EXPECT_FLOAT_EQ(underline->rect.x, first->origin.x);
  EXPECT_FLOAT_EQ(underline->rect.Right(), second->origin.x);
  EXPECT_EQ(underline->fill, first->color);
  EXPECT_FLOAT_EQ(underline->fill.alpha, 0.5F);
}

TEST_F(ComposeTest, BoldAndItalicRunsDrawWithSyntheticStyles) {
  const auto parsed = umbra::player::AssParser::Parse(
      "[Events]\nFormat: Start,End,Text\n"
      "Dialogue: 0:00:00.00,0:00:02.00,"
      "A{\\b1}B{\\b0\\i1}C{\\b1}D{\\r}E\n");
  ASSERT_EQ(parsed.cues.size(), 1U);
  const DrawList list = Captions(parsed.cues, 500000);
  std::vector<GlyphStyle> styles;
  for (const DrawCommand& command : list.Commands()) {
    if (const auto* glyph = std::get_if<GlyphCommand>(&command)) {
      styles.push_back(glyph->style);
    }
  }
  ASSERT_EQ(styles.size(), 5U);
  EXPECT_EQ(styles[0], (GlyphStyle{.bold = false, .italic = false}));
  EXPECT_EQ(styles[1], (GlyphStyle{.bold = true, .italic = false}));
  EXPECT_EQ(styles[2], (GlyphStyle{.bold = false, .italic = true}));
  EXPECT_EQ(styles[3], (GlyphStyle{.bold = true, .italic = true}));
  EXPECT_EQ(styles[4], (GlyphStyle{.bold = false, .italic = false}));
}

TEST_F(ComposeTest, RendersAssLinesAndKeepsPositionedCuesOverlapping) {
  const auto parsed = umbra::player::AssParser::Parse(
      "[Script Info]\nPlayResX: 480\nPlayResY: 270\n"
      "[Events]\nFormat: Start,End,Text\n"
      "Dialogue: 0:00:00.00,0:00:02.00,"
      "{\\an7\\pos(100,80)}A\\NB\n"
      "Dialogue: 0:00:00.00,0:00:02.00,"
      "{\\an7\\pos(100,80)}C\n");
  ASSERT_EQ(parsed.cues.size(), 2U);
  const DrawList list = Captions(parsed.cues, 1000000);
  ASSERT_EQ(list.Size(), 5U);
  const auto* first = std::get_if<RoundedRectCommand>(list.Commands().data());
  const auto* second = std::get_if<RoundedRectCommand>(&list.Commands()[1]);
  const auto* first_glyph = std::get_if<GlyphCommand>(&list.Commands()[2]);
  const auto* second_glyph = std::get_if<GlyphCommand>(&list.Commands()[3]);
  const auto* third_glyph = std::get_if<GlyphCommand>(&list.Commands()[4]);
  ASSERT_NE(first, nullptr);
  ASSERT_NE(second, nullptr);
  ASSERT_NE(first_glyph, nullptr);
  ASSERT_NE(second_glyph, nullptr);
  ASSERT_NE(third_glyph, nullptr);
  EXPECT_FLOAT_EQ(first->rect.x, 100.0F);
  EXPECT_FLOAT_EQ(first->rect.y, 80.0F);
  EXPECT_FLOAT_EQ(second->rect.x, 100.0F);
  EXPECT_FLOAT_EQ(second->rect.y, 80.0F);
  EXPECT_GT(second_glyph->origin.y, first_glyph->origin.y);
  EXPECT_FLOAT_EQ(third_glyph->origin.y, first_glyph->origin.y);
}

TEST_F(ComposeTest, PositionedCaptionsFollowTheFittedVideoRectangle) {
  const auto parsed = umbra::player::AssParser::Parse(
      "[Script Info]\nPlayResX: 100\nPlayResY: 100\n"
      "[Events]\nFormat: Start,End,Text\n"
      "Dialogue: 0:00:00.00,0:00:02.00,{\\an5\\pos(50,50)}A\n"
      "Dialogue: 0:00:00.00,0:00:02.00,{\\an7\\pos(0,0)}B\n");
  ASSERT_EQ(parsed.cues.size(), 2U);
  const DrawList full =
      RunCaptions(parsed.cues, 1000000, Size{480, 270}, {}, Rect{});
  const Rect video{60, 0, 360, 270};
  const DrawList fitted =
      RunCaptions(parsed.cues, 1000000, Size{480, 270}, {}, video);
  ASSERT_EQ(fitted.Size(), full.Size());
  const auto* centre =
      std::get_if<RoundedRectCommand>(fitted.Commands().data());
  const auto* corner = std::get_if<RoundedRectCommand>(&fitted.Commands()[1]);
  ASSERT_NE(centre, nullptr);
  ASSERT_NE(corner, nullptr);
  EXPECT_NEAR(centre->rect.Centre().x, video.Centre().x, 0.5F);
  EXPECT_NEAR(centre->rect.Centre().y, video.Centre().y, 0.5F);
  EXPECT_NEAR(corner->rect.x, video.x, 0.5F);
  EXPECT_NEAR(corner->rect.y, video.y, 0.5F);
  EXPECT_NE(fitted, full);
}

TEST_F(ComposeTest, WebVttCaptionsStayOnTheWindowViewport) {
  const auto webvtt = umbra::player::WebVttParser::Parse(
      "WEBVTT\n\n00:00.000 --> 00:02.000\nV\n");
  ASSERT_EQ(webvtt.cues.size(), 1U);
  EXPECT_EQ(RunCaptions(webvtt.cues, 1000000, Size{480, 270}, {},
                        Rect{60, 0, 360, 270}),
            Captions(webvtt.cues, 1000000));
}

float FirstGlyphSize(const DrawList& list) {
  for (const DrawCommand& command : list.Commands()) {
    if (const auto* glyph = std::get_if<GlyphCommand>(&command)) {
      return glyph->font_size;
    }
  }
  return 0.0F;
}

constexpr std::string_view kStyledAss =
    "[Script Info]\nPlayResX: 640\nPlayResY: 360\n"
    "[V4+ Styles]\nFormat: Name, Fontsize\nStyle: Main,20\n"
    "[Events]\nFormat: Start,End,Style,Text\n"
    "Dialogue: 0:00:00.00,0:00:02.00,Main,{\\an7}Scaled\n";

TEST_F(ComposeTest, ScalesAssFontSizeFromScriptUnitsToTheVideoRectangle) {
  const auto parsed = umbra::player::AssParser::Parse(kStyledAss);
  ASSERT_EQ(parsed.cues.size(), 1U);
  const float same = FirstGlyphSize(RunCaptions(
      parsed.cues, 1000000, Size{480, 270}, {}, Rect{0, 0, 480, 360}));
  EXPECT_FLOAT_EQ(same, 20.0F);
  const float doubled = FirstGlyphSize(RunCaptions(
      parsed.cues, 1000000, Size{480, 270}, {}, Rect{0, 0, 480, 720}));
  EXPECT_FLOAT_EQ(doubled, 40.0F);
  const float letterboxed = FirstGlyphSize(RunCaptions(
      parsed.cues, 1000000, Size{480, 270}, {}, Rect{0, 70, 480, 180}));
  EXPECT_FLOAT_EQ(letterboxed, 10.0F);
}

TEST_F(ComposeTest, ScalesAssFontSizeFromTheWindowBeforeTheFirstFrame) {
  const auto parsed = umbra::player::AssParser::Parse(kStyledAss);
  ASSERT_EQ(parsed.cues.size(), 1U);
  EXPECT_FLOAT_EQ(FirstGlyphSize(Captions(parsed.cues, 1000000)), 15.0F);
}

TEST_F(ComposeTest, AppliesTheCaptionSizePreferenceOnTopOfAssScaling) {
  const auto parsed = umbra::player::AssParser::Parse(kStyledAss);
  ASSERT_EQ(parsed.cues.size(), 1U);
  penumbra::CaptionPreferences preferences;
  preferences.font_size_scale = 2.0;
  EXPECT_FLOAT_EQ(
      FirstGlyphSize(RunCaptions(parsed.cues, 1000000, Size{480, 270},
                                 preferences, Rect{0, 0, 480, 720})),
      80.0F);
}

TEST_F(ComposeTest, LeavesNonAssRunSizesInRendererPixels) {
  auto cue = CaptionCue("Plain");
  cue.runs[0].font_size = 20.0;
  EXPECT_FLOAT_EQ(FirstGlyphSize(RunCaptions({cue}, 500000, Size{480, 270}, {},
                                             Rect{0, 0, 480, 720})),
                  20.0F);
}

TEST_F(ComposeTest, ScalesFrameRelativeRunSizesByTheVideoRectangleHeight) {
  auto cue = CaptionCue("Framed");
  cue.runs[0].font_size = 5.0;
  cue.font_size_basis_height = 100.0;
  EXPECT_FLOAT_EQ(FirstGlyphSize(RunCaptions({cue}, 500000, Size{480, 270}, {},
                                             Rect{0, 0, 480, 400})),
                  20.0F);
  EXPECT_FLOAT_EQ(FirstGlyphSize(RunCaptions({cue}, 500000, Size{480, 270}, {},
                                             Rect{0, 70, 480, 200})),
                  10.0F);
  cue.font_size_basis_height = 0.0;
  EXPECT_FLOAT_EQ(FirstGlyphSize(RunCaptions({cue}, 500000, Size{480, 270}, {},
                                             Rect{0, 0, 480, 400})),
                  5.0F);
}

TEST_F(ComposeTest, IgnoresAnAssCueWithoutAScriptHeight) {
  auto parsed = umbra::player::AssParser::Parse(kStyledAss);
  ASSERT_EQ(parsed.cues.size(), 1U);
  parsed.cues[0].ass_script_height = 0.0;
  EXPECT_FLOAT_EQ(
      FirstGlyphSize(RunCaptions(parsed.cues, 1000000, Size{480, 270}, {},
                                 Rect{0, 0, 480, 720})),
      20.0F);
}

TEST_F(ComposeTest, ClipsAssGlyphsThatOverflowTheVideoRectangle) {
  const auto parsed = umbra::player::AssParser::Parse(
      "[Events]\nFormat: Start,End,Text\n"
      "Dialogue: 0:00:00.00,0:00:02.00,{\\an7}Wide caption\\NSecond line\n");
  ASSERT_EQ(parsed.cues.size(), 1U);
  const Rect video{200, 100, 35, 30};
  const DrawList list =
      RunCaptions(parsed.cues, 1000000, Size{480, 270}, {}, video);
  ASSERT_GE(list.Size(), 4U);
  const auto* clip = std::get_if<PushClipCommand>(&list.Commands()[1]);
  ASSERT_NE(clip, nullptr);
  EXPECT_EQ(clip->rect, video);
  EXPECT_TRUE(std::holds_alternative<PopClipCommand>(list.Commands().back()));
}

TEST_F(ComposeTest, PlacesPercentageWebVttCuesByLineAndPosition) {
  const auto webvtt = umbra::player::WebVttParser::Parse(
      "WEBVTT\n\n00:00.000 --> 00:02.000 "
      "line:30% position:25% size:80%\nV\n");
  ASSERT_EQ(webvtt.cues.size(), 1U);
  ASSERT_FALSE(webvtt.cues[0].snap_to_lines);
  const DrawList list = Captions(webvtt.cues, 1000000);
  const auto* box = std::get_if<RoundedRectCommand>(list.Commands().data());
  ASSERT_NE(box, nullptr);
  EXPECT_FLOAT_EQ(box->rect.y, 81.0F);
  EXPECT_NEAR(box->rect.Centre().x, 120.0F, 0.001F);
  const auto ass = umbra::player::AssParser::Parse(
      "[Events]\nFormat: Start,End,Text\n"
      "Dialogue: 0:00:00.00,0:00:02.00,{\\an7}A\n");
  ASSERT_EQ(ass.cues.size(), 1U);
  const std::vector cues = {ass.cues[0], webvtt.cues[0]};
  const DrawList mixed = Captions(cues, 1000000);
  ASSERT_EQ(mixed.Size(), 4U);
  const auto* second = std::get_if<RoundedRectCommand>(&mixed.Commands()[1]);
  ASSERT_NE(second, nullptr);
  EXPECT_EQ(second->rect, box->rect);
}

TEST_F(ComposeTest, PlacesSnappedWebVttLinesFromTheTopAndBottom) {
  const auto webvtt = umbra::player::WebVttParser::Parse(
      "WEBVTT\n\n00:00.000 --> 00:02.000 line:0\nTop\n\n"
      "00:00.000 --> 00:02.000 line:-2\nBottom\n\n"
      "00:00.000 --> 00:02.000\nAuto\n");
  ASSERT_EQ(webvtt.cues.size(), 3U);
  EXPECT_FALSE(webvtt.cues[0].line_auto);
  EXPECT_TRUE(webvtt.cues[2].line_auto);
  const auto boxes = CaptionBoxes(Captions(webvtt.cues, 1000000));
  ASSERT_EQ(boxes.size(), 3U);
  EXPECT_FLOAT_EQ(boxes[0].y, 0.0F);
  EXPECT_FLOAT_EQ(boxes[2].Bottom(), 270.0F);
  EXPECT_FLOAT_EQ(boxes[1].Bottom(), boxes[2].y);
}

TEST_F(ComposeTest, WrapsWideWebVttCuesWithoutMovingTheirAnchors) {
  restyle_ = UseBaseTokenMetrics;
  const auto webvtt = umbra::player::WebVttParser::Parse(
      "WEBVTT\n\n"
      "00:00.000 --> 00:02.000 line:0 position:80%,line-left size:90%\n"
      "Wide words wrap before the edge\n\n"
      "00:00.100 --> 00:02.000 line:4 position:10%,center size:90%\n"
      "Wide words wrap before the edge\n\n"
      "00:00.200 --> 00:02.000 line:8 position:20%,line-right size:90%\n"
      "Wide words wrap before the edge\n");
  ASSERT_EQ(webvtt.cues.size(), 3U);
  const auto boxes = CaptionBoxes(Captions(webvtt.cues, 1000000));
  ASSERT_EQ(boxes.size(), 3U);

  constexpr float kTolerance = 1.0F;
  constexpr float kWidth = 480.0F;
  constexpr float kMaximumWidth = kWidth * 0.2F;
  const Style style = style_;
  const float step = style.font_caption + (2 * CaptionPaddingPx(style));
  EXPECT_NEAR(boxes[0].Centre().x, kWidth * 0.9F, kTolerance);
  EXPECT_NEAR(boxes[1].Centre().x, kWidth * 0.1F, kTolerance);
  EXPECT_NEAR(boxes[2].Centre().x, kWidth * 0.1F, kTolerance);
  for (const Rect& box : boxes) {
    EXPECT_LE(box.width, kMaximumWidth + kTolerance);
    EXPECT_GT(box.height, step);
  }
}

TEST_F(ComposeTest, KeepsA608CaptionInTheLastColumnVisible) {
  auto cue = PercentLineCue("W", 0);
  cue.position = 96.875;
  cue.position_alignment = "line-left";
  cue.alignment = "start";
  const DrawList list = Captions({cue}, 500000);
  const auto boxes = CaptionBoxes(list);
  ASSERT_EQ(boxes.size(), 1U);

  constexpr float kViewportWidth = 480.0F;
  const Style style = style_;
  EXPECT_FLOAT_EQ(boxes[0].Right(), kViewportWidth);
  EXPECT_NEAR(
      boxes[0].width,
      (Advance("W") * style.font_caption) + (2 * CaptionPaddingPx(style)),
      1.0F);
}

TEST_F(ComposeTest, MovesOverlappingWebVttBoxesInTheirSnapDirection) {
  restyle_ = UseBaseTokenMetrics;
  const auto webvtt = umbra::player::WebVttParser::Parse(
      "WEBVTT\n\n"
      "00:00.000 --> 00:02.000 line:2 position:50%,center\nTop A\n\n"
      "00:00.100 --> 00:02.000 line:2 position:50%,center\nTop B\n\n"
      "00:00.200 --> 00:02.000 line:2 position:10%,line-left\nSide\n\n"
      "00:00.300 --> 00:02.000 line:-1 position:50%,center\nBottom A\n\n"
      "00:00.400 --> 00:02.000 line:-1 position:50%,center\nBottom B\n");
  ASSERT_EQ(webvtt.cues.size(), 5U);
  const auto boxes = CaptionBoxes(Captions(webvtt.cues, 1000000));
  ASSERT_EQ(boxes.size(), 5U);
  const Style style = style_;
  const float step = style.font_caption + (2 * CaptionPaddingPx(style));
  constexpr float kTolerance = 1.0F;
  EXPECT_NEAR(boxes[0].y, 2 * step, kTolerance);
  EXPECT_NEAR(boxes[1].y, 3 * step, kTolerance);
  EXPECT_NEAR(boxes[2].y, 4 * step, kTolerance);
  EXPECT_NEAR(boxes[2].Centre().x, 264.0F, kTolerance);
  EXPECT_NEAR(boxes[3].y, 270.0F - step, kTolerance);
  EXPECT_NEAR(boxes[4].y, 270.0F - (2 * step), kTolerance);
}

TEST_F(ComposeTest, SnapsTheFirstLineOfMultilineWebVttCues) {
  const auto webvtt = umbra::player::WebVttParser::Parse(
      "WEBVTT\n\n"
      "00:00.000 --> 00:02.000 line:-3 position:10%,line-left "
      "size:40%\nA\nB\n\n"
      "00:00.100 --> 00:02.000 line:-1 position:90%,line-right "
      "size:40%\nC\nD\n");
  ASSERT_EQ(webvtt.cues.size(), 2U);
  const auto boxes = CaptionBoxes(Captions(webvtt.cues, 1000000));
  ASSERT_EQ(boxes.size(), 2U);
  const Style style = style_;
  const float step = style.font_caption + (2 * CaptionPaddingPx(style));
  constexpr float kTolerance = 1.0F;
  EXPECT_NEAR(boxes[0].y, 270.0F - (3 * step), kTolerance);
  EXPECT_NEAR(boxes[1].y, 270.0F - (2 * step), kTolerance);
  EXPECT_LE(boxes[1].Bottom(), 270.0F);
}

struct SpecPlacementCase {
  std::optional<double> position;
  std::string position_alignment;
  double size;
  std::string text_align;
  std::optional<double> line_percent;
  std::string line_align;
  int snap_line;
};

float SpecMaximumSize(const std::string& position_alignment, float position) {
  if (position_alignment == "line-left") {
    return 100.0F - position;
  }
  if (position_alignment == "line-right") {
    return position;
  }
  return position <= 50.0F ? 2 * position : 2 * (100.0F - position);
}

std::string SpecComputedPositionAlignment(const SpecPlacementCase& item) {
  if (!item.position_alignment.empty()) {
    return item.position_alignment;
  }
  if (item.text_align == "left" || item.text_align == "start") {
    return "line-left";
  }
  if (item.text_align == "right" || item.text_align == "end") {
    return "line-right";
  }
  return "center";
}

float SpecComputedPosition(const SpecPlacementCase& item) {
  if (item.position.has_value()) {
    return static_cast<float>(*item.position);
  }
  if (item.text_align == "left") {
    return 0.0F;
  }
  if (item.text_align == "right") {
    return 100.0F;
  }
  return 50.0F;
}

float SpecTextLeft(const SpecPlacementCase& item, float viewport_width,
                   float text_width) {
  const float position = SpecComputedPosition(item);
  const std::string position_alignment = SpecComputedPositionAlignment(item);
  const float size = std::min(static_cast<float>(item.size),
                              SpecMaximumSize(position_alignment, position)) *
                     viewport_width / 100.0F;
  const float anchor = position * viewport_width / 100.0F;
  float box_left = anchor - (size / 2);
  if (position_alignment == "line-left") {
    box_left = anchor;
  } else if (position_alignment == "line-right") {
    box_left = anchor - size;
  }
  const float width = std::min(text_width, size);
  if (item.text_align == "center") {
    return box_left + ((size - width) / 2);
  }
  if (item.text_align == "right" || item.text_align == "end") {
    return box_left + size - width;
  }
  return box_left;
}

float SpecTextTop(const SpecPlacementCase& item, float viewport_height,
                  float step, float text_height) {
  if (item.line_percent.has_value()) {
    const float anchor =
        static_cast<float>(*item.line_percent) * viewport_height / 100.0F;
    if (item.line_align == "center") {
      return anchor - (text_height / 2);
    }
    if (item.line_align == "end") {
      return anchor - text_height;
    }
    return anchor;
  }
  if (item.snap_line >= 0) {
    return static_cast<float>(item.snap_line) * step;
  }
  return viewport_height - (static_cast<float>(-item.snap_line) * step);
}

std::string SpecSettingsOf(const SpecPlacementCase& item) {
  std::string settings;
  if (item.line_percent.has_value()) {
    settings += " line:" + std::to_string(*item.line_percent) + "%";
    if (!item.line_align.empty()) {
      settings += "," + item.line_align;
    }
  } else if (item.snap_line != -1) {
    settings += " line:" + std::to_string(item.snap_line);
  }
  if (item.position.has_value()) {
    settings += " position:" + std::to_string(*item.position) + "%";
    if (!item.position_alignment.empty()) {
      settings += "," + item.position_alignment;
    }
  }
  settings += " size:" + std::to_string(item.size) + "%";
  settings += " align:" + item.text_align;
  return settings;
}

TEST_F(ComposeTest, WebVttSingleCueBoxesFollowTheSpecificationMatrix) {
  const std::vector<std::optional<double>> positions = {
      std::nullopt, 0.0, 20.0, 50.0, 70.0, 100.0};
  const std::vector<std::string> position_alignments = {"", "line-left",
                                                        "center", "line-right"};
  const std::vector<double> sizes = {100.0, 60.0, 30.0};
  const std::vector<std::string> text_aligns = {"start", "left", "center",
                                                "end", "right"};
  const std::vector<float> widths = {480.0F, 640.0F};
  std::size_t checked = 0;
  for (const float viewport_width : widths) {
    for (const auto& position : positions) {
      for (const auto& position_alignment : position_alignments) {
        if (!position.has_value() && !position_alignment.empty()) {
          continue;
        }
        for (const double size : sizes) {
          for (const auto& text_align : text_aligns) {
            const SpecPlacementCase item{
                .position = position,
                .position_alignment = position_alignment,
                .size = size,
                .text_align = text_align,
                .line_percent = std::nullopt,
                .line_align = "",
                .snap_line = 2};
            const auto webvtt = umbra::player::WebVttParser::Parse(
                "WEBVTT\n\n00:00.000 --> 00:02.000 line:2" +
                SpecSettingsOf(item).substr(0) + "\nCaption text\n");
            ASSERT_EQ(webvtt.cues.size(), 1U) << SpecSettingsOf(item);
            const auto boxes = CaptionBoxes(
                RunCaptions(webvtt.cues, 1000000, Size{viewport_width, 270}));
            ASSERT_EQ(boxes.size(), 1U) << SpecSettingsOf(item);
            EXPECT_NEAR(boxes[0].x,
                        SpecTextLeft(item, viewport_width, boxes[0].width),
                        1.0F)
                << viewport_width << SpecSettingsOf(item);
            ++checked;
          }
        }
      }
    }
  }
  EXPECT_GT(checked, 400U);
}

TEST_F(ComposeTest, WebVttCueLinesFollowTheSpecificationMatrix) {
  const auto probe = umbra::player::WebVttParser::Parse(
      "WEBVTT\n\n00:00.000 --> 00:02.000\nProbe\n");
  ASSERT_EQ(probe.cues.size(), 1U);
  ASSERT_EQ(CaptionBoxes(Captions(probe.cues, 1000000)).size(), 1U);
  const Style style = style_;
  const float step = style.font_caption + (2 * CaptionPaddingPx(style));
  const std::vector<int> snap_lines = {0, 1, 3, 5, -1, -2, -4, -5};
  const std::vector<double> percents = {0.0, 25.0, 50.0, 75.0, 90.0};
  const std::vector<std::string> line_aligns = {"", "center", "end"};
  std::size_t checked = 0;
  for (const int line : snap_lines) {
    const SpecPlacementCase item{.position = std::nullopt,
                                 .position_alignment = "",
                                 .size = 100.0,
                                 .text_align = "center",
                                 .line_percent = std::nullopt,
                                 .line_align = "",
                                 .snap_line = line};
    const auto webvtt = umbra::player::WebVttParser::Parse(
        "WEBVTT\n\n00:00.000 --> 00:02.000" + SpecSettingsOf(item) +
        "\nCaption text\n");
    ASSERT_EQ(webvtt.cues.size(), 1U);
    const auto boxes = CaptionBoxes(Captions(webvtt.cues, 1000000));
    ASSERT_EQ(boxes.size(), 1U);
    EXPECT_NEAR(boxes[0].y, SpecTextTop(item, 270.0F, step, boxes[0].height),
                1.0F)
        << line;
    ++checked;
  }
  for (const double percent : percents) {
    for (const auto& line_align : line_aligns) {
      const SpecPlacementCase item{.position = std::nullopt,
                                   .position_alignment = "",
                                   .size = 100.0,
                                   .text_align = "center",
                                   .line_percent = percent,
                                   .line_align = line_align,
                                   .snap_line = 0};
      const auto webvtt = umbra::player::WebVttParser::Parse(
          "WEBVTT\n\n00:00.000 --> 00:02.000" + SpecSettingsOf(item) +
          "\nCaption text\n");
      ASSERT_EQ(webvtt.cues.size(), 1U) << SpecSettingsOf(item);
      const auto boxes = CaptionBoxes(Captions(webvtt.cues, 1000000));
      ASSERT_EQ(boxes.size(), 1U);
      const float expected =
          std::clamp(SpecTextTop(item, 270.0F, step, boxes[0].height), 0.0F,
                     270.0F - boxes[0].height);
      EXPECT_NEAR(boxes[0].y, expected, 1.0F) << SpecSettingsOf(item);
      ++checked;
    }
  }
  EXPECT_GE(checked, 23U);
}

TEST_F(ComposeTest, WebVttOverlapFollowsTheCueBoxesAndNotTheTextWidth) {
  const std::vector<std::pair<std::string, std::string>> pairs = {
      {"line:2 position:25%,center size:50%",
       "line:2 position:75%,center size:50%"},
      {"line:2 position:25%,center size:50%",
       "line:2 position:74%,center size:51%"},
      {"line:2 position:50%,center size:80%",
       "line:2 position:50%,center size:80%"},
      {"line:2 position:0%,line-left size:40%",
       "line:2 position:40%,line-left size:60%"},
      {"line:2 position:0%,line-left size:41%",
       "line:2 position:40%,line-left size:60%"},
      {"line:-1 position:30%,center size:60%",
       "line:-1 position:70%,center size:60%"},
  };
  const std::vector<bool> stacked = {false, true, true, false, true, true};
  ASSERT_EQ(pairs.size(), stacked.size());
  const auto probe = umbra::player::WebVttParser::Parse(
      "WEBVTT\n\n00:00.000 --> 00:02.000\nProbe\n");
  ASSERT_EQ(CaptionBoxes(Captions(probe.cues, 1000000)).size(), 1U);
  const Style style = style_;
  const float step = style.font_caption + (2 * CaptionPaddingPx(style));
  for (std::size_t index = 0; index < pairs.size(); ++index) {
    const auto webvtt = umbra::player::WebVttParser::Parse(
        "WEBVTT\n\n00:00.000 --> 00:02.000 " + pairs[index].first +
        "\nA\n\n00:00.100 --> 00:02.000 " + pairs[index].second + "\nB\n");
    ASSERT_EQ(webvtt.cues.size(), 2U) << index;
    const auto boxes = CaptionBoxes(Captions(webvtt.cues, 1000000));
    ASSERT_EQ(boxes.size(), 2U) << index;
    const float distance = std::abs(boxes[1].y - boxes[0].y);
    EXPECT_NEAR(distance, stacked[index] ? step : 0.0F, 1.0F) << index;
  }
}

TEST_F(ComposeTest, ShowsAnOverflowingWebVttCueOnceARowOpens) {
  const auto webvtt = umbra::player::WebVttParser::Parse(
      "WEBVTT\n\n"
      "00:00.000 --> 00:01.000 line:-1\nA\n\n"
      "00:00.100 --> 00:02.000 line:-1\nB\n\n"
      "00:00.200 --> 00:02.000 line:-1\nC\n");
  ASSERT_EQ(webvtt.cues.size(), 3U);
  const Style style = testing::ThemeStyle();
  const float step = style.font_caption + (2 * CaptionPaddingPx(style));
  const Size viewport{480, 2 * step};
  const auto drawn_glyphs = [&](std::int64_t media_time_us) {
    const auto draw = RunCaptions(webvtt.cues, media_time_us, viewport);
    std::vector<std::uint32_t> glyphs;
    for (const DrawCommand& command : draw.Commands()) {
      if (const auto* glyph = std::get_if<GlyphCommand>(&command)) {
        glyphs.push_back(glyph->glyph);
      }
    }
    return glyphs;
  };
  const auto glyph_of = [](std::string_view text) {
    return Shaper().Shape(text, TextDirection::kLeftToRight).glyphs.at(0).glyph;
  };
  EXPECT_EQ(drawn_glyphs(500000), (std::vector{glyph_of("A"), glyph_of("B")}));
  EXPECT_EQ(drawn_glyphs(1500000), (std::vector{glyph_of("B"), glyph_of("C")}));
}

TEST_F(ComposeTest, FitsALowPositiveWebVttLineOnItsGrid) {
  const auto webvtt = umbra::player::WebVttParser::Parse(
      "WEBVTT\n\n00:00.000 --> 00:02.000 line:100\nA\nB\n");
  ASSERT_EQ(webvtt.cues.size(), 1U);
  const auto boxes = CaptionBoxes(Captions(webvtt.cues, 1000000));
  ASSERT_EQ(boxes.size(), 1U);
  const Style style = style_;
  const float step = style.font_caption + (2 * CaptionPaddingPx(style));
  constexpr float kViewportHeight = 270.0F;
  constexpr float kTolerance = 1.0F;
  const float last_row = std::floor((kViewportHeight - boxes[0].height) / step);
  const float last_row_y = last_row * step;
  EXPECT_NEAR(boxes[0].y, last_row_y, kTolerance);
  EXPECT_LE(boxes[0].Bottom(), kViewportHeight);
}

TEST_F(ComposeTest, AlignsWebVttCuesByTheirAlignmentWhenPositionIsAutomatic) {
  const auto webvtt = umbra::player::WebVttParser::Parse(
      "WEBVTT\n\n00:00.000 --> 00:02.000 align:start line:0\nS\n\n"
      "00:00.000 --> 00:02.000 align:end line:2\nE\n\n"
      "00:00.000 --> 00:02.000 align:left line:4\nL\n\n"
      "00:00.000 --> 00:02.000 align:right line:6\nR\n");
  ASSERT_EQ(webvtt.cues.size(), 4U);
  const auto boxes = CaptionBoxes(Captions(webvtt.cues, 1000000));
  ASSERT_EQ(boxes.size(), 4U);
  EXPECT_FLOAT_EQ(boxes[0].x, 240.0F);
  EXPECT_FLOAT_EQ(boxes[1].Right(), 240.0F);
  EXPECT_FLOAT_EQ(boxes[2].x, 0.0F);
  EXPECT_FLOAT_EQ(boxes[3].Right(), 480.0F);
}

TEST_F(ComposeTest, AnchorsRightToLeftWebVttCuesFromTheResolvedEdge) {
  const auto webvtt = umbra::player::WebVttParser::Parse(
      "WEBVTT\n\n00:00.000 --> 00:02.000 align:start line:0\nשלום\n\n"
      "00:00.000 --> 00:02.000 align:end position:25% line:2\nשלום\n\n"
      "00:00.000 --> 00:02.000 align:start position:75% line:4\nשלום\n\n"
      "00:00.000 --> 00:02.000 align:start position:75%,line-left "
      "line:6\nשלום\n");
  ASSERT_EQ(webvtt.cues.size(), 4U);
  const auto boxes = CaptionBoxes(Captions(webvtt.cues, 1000000));
  ASSERT_EQ(boxes.size(), 4U);
  EXPECT_FLOAT_EQ(boxes[0].Right(), 240.0F);
  EXPECT_FLOAT_EQ(boxes[1].x, 120.0F);
  EXPECT_FLOAT_EQ(boxes[2].Right(), 360.0F);
  EXPECT_FLOAT_EQ(boxes[3].Right(), 480.0F);
}

TEST_F(ComposeTest, KeepsNonSnappedWebVttBoxesAtTheLogicalMidpoint) {
  const auto parsed = umbra::player::WebVttParser::Parse(
      "WEBVTT\n\n00:00.000 --> 00:02.000 align:start line:40%\n"
      "This wide caption contains enough words to wrap at half the "
      "viewport.\n");
  ASSERT_EQ(parsed.cues.size(), 1U);
  const auto boxes = CaptionBoxes(Captions(parsed.cues, 1000000));
  ASSERT_EQ(boxes.size(), 1U);
  EXPECT_FLOAT_EQ(boxes[0].x, 240.0F);
  EXPECT_FLOAT_EQ(boxes[0].y, 108.0F);
  EXPECT_LE(boxes[0].width, 240.0F);
  EXPECT_GT(boxes[0].height, style_.font_caption * 2);
}

TEST_F(ComposeTest, AnchorsExplicitWebVttMidpointsAtHalfTheViewport) {
  const auto webvtt = umbra::player::WebVttParser::Parse(
      "WEBVTT\n\n"
      "00:00.000 --> 00:02.000 position:50% align:left line:0\nL\n\n"
      "00:00.000 --> 00:02.000 align:right position:50% line:2\nR\n\n"
      "00:00.000 --> 00:02.000 align:start position:50% line:4\nS\n\n"
      "00:00.000 --> 00:02.000 position:50% align:end line:6\nE\n");
  ASSERT_EQ(webvtt.cues.size(), 4U);
  const auto boxes = CaptionBoxes(Captions(webvtt.cues, 1000000));
  ASSERT_EQ(boxes.size(), 4U);
  constexpr float kMidpoint = 240.0F;
  constexpr float kTolerance = 1.0F;
  EXPECT_NEAR(boxes[0].x, kMidpoint, kTolerance);
  EXPECT_NEAR(boxes[1].Right(), kMidpoint, kTolerance);
  EXPECT_NEAR(boxes[2].x, kMidpoint, kTolerance);
  EXPECT_NEAR(boxes[3].Right(), kMidpoint, kTolerance);
}

TEST_F(ComposeTest, AWordWiderThanTheCueSizeKeepsItsOwnLine) {
  auto cue = CaptionCue("Short Supercalifragilisticexpialidocious end");
  cue.size = 20;
  const DrawList list = RunCaptions({cue}, 500000, Size{480, 270});
  const auto boxes = CaptionBoxes(list);
  ASSERT_EQ(boxes.size(), 1U);
  EXPECT_LE(boxes[0].width, 96.0F);
  std::set<float> baselines;
  for (const DrawCommand& command : list.Commands()) {
    if (const auto* glyph = std::get_if<GlyphCommand>(&command)) {
      baselines.insert(glyph->origin.y);
    }
  }
  EXPECT_EQ(baselines.size(), 3U);
}

TEST_F(ComposeTest, WrappingKeepsEveryGlyphOfRightToLeftText) {
  const auto glyphs_of = [&](double size) {
    auto cue = CaptionCue("one two three four five six seven");
    cue.right_to_left = true;
    cue.size = size;
    const std::uint32_t space =
        Shaper().Shape(" ", TextDirection::kRightToLeft).glyphs.front().glyph;
    std::vector<std::uint32_t> glyphs;
    for (const DrawCommand& command :
         RunCaptions({cue}, 500000, Size{480, 270}).Commands()) {
      if (const auto* glyph = std::get_if<GlyphCommand>(&command)) {
        if (glyph->glyph != space) {
          glyphs.push_back(glyph->glyph);
        }
      }
    }
    std::ranges::sort(glyphs);
    return glyphs;
  };
  const auto whole = glyphs_of(100);
  EXPECT_FALSE(whole.empty());
  EXPECT_EQ(glyphs_of(20), whole);
}

TEST_F(ComposeTest, WrapsCjkTextThatHasNoSpaces) {
  std::string text;
  for (int index = 0; index < 40; ++index) {
    text += "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E";
  }
  const auto cue = CaptionCue(text);
  const DrawList list = RunCaptions({cue}, 500000, Size{480, 270});
  std::set<float> baselines;
  float right_edge = 0;
  for (const DrawCommand& command : list.Commands()) {
    if (const auto* glyph = std::get_if<GlyphCommand>(&command)) {
      baselines.insert(glyph->origin.y);
      right_edge = std::max(right_edge, glyph->origin.x);
    }
  }
  EXPECT_GT(baselines.size(), 1U);
  EXPECT_LE(right_edge, 480.0F);
}

TEST_F(ComposeTest, WrapsLongHyphenatedWordAfterTheHyphen) {
  const std::string word = "well-known-and-extremely-long-hyphenated-compound";
  auto cue = CaptionCue(word + word);
  cue.size = 40;
  const DrawList list = RunCaptions({cue}, 500000, Size{480, 270});
  std::set<float> baselines;
  for (const DrawCommand& command : list.Commands()) {
    if (const auto* glyph = std::get_if<GlyphCommand>(&command)) {
      baselines.insert(glyph->origin.y);
    }
  }
  EXPECT_GT(baselines.size(), 1U);
}

TEST_F(ComposeTest, KeepsLineBreaksAsSeparateCaptionLines) {
  const auto webvtt = umbra::player::WebVttParser::Parse(
      "WEBVTT\n\n00:00.000 --> 00:02.000\nFirst\nSecond line\n");
  ASSERT_EQ(webvtt.cues.size(), 1U);
  const DrawList list = Captions(webvtt.cues, 1000000);
  const auto boxes = CaptionBoxes(list);
  ASSERT_EQ(boxes.size(), 1U);
  const Style style = style_;
  EXPECT_GT(boxes[0].height, 2 * style.font_caption);
  std::set<float> baselines;
  for (const DrawCommand& command : list.Commands()) {
    if (const auto* glyph = std::get_if<GlyphCommand>(&command)) {
      baselines.insert(glyph->origin.y);
    }
  }
  EXPECT_EQ(baselines.size(), 2U);
}

TEST_F(ComposeTest, MirrorsStartAndEndAlignmentForRightToLeftCues) {
  auto cue = CaptionCue("A");
  cue.right_to_left = true;
  cue.alignment = "start";
  cue.position_alignment = "auto";
  const auto boxes = CaptionBoxes(RunCaptions({cue}, 500000, Size{480, 270}));
  ASSERT_EQ(boxes.size(), 1U);
  EXPECT_FLOAT_EQ(boxes[0].Right(), 480.0F);
}

TEST_F(ComposeTest, AvoidsOverlapsForAlignmentOnlyAssCues) {
  for (const std::string alignment : {"2", "8"}) {
    std::string script =
        "[Events]\nFormat: Start,End,Text\n"
        "Dialogue: 0:00:00.00,0:00:02.00,{\\an";
    script += alignment;
    script += "}A\nDialogue: 0:00:00.00,0:00:02.00,{\\an";
    script += alignment;
    script += "}B\n";
    const auto parsed = umbra::player::AssParser::Parse(script);
    ASSERT_EQ(parsed.cues.size(), 2U);
    const DrawList list = Captions(parsed.cues, 1000000);
    ASSERT_EQ(list.Size(), 4U);
    const auto* first = std::get_if<RoundedRectCommand>(list.Commands().data());
    const auto* second = std::get_if<RoundedRectCommand>(&list.Commands()[1]);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    if (alignment == "2") {
      EXPECT_LE(second->rect.Bottom(), first->rect.y);
    } else {
      EXPECT_GE(second->rect.y, first->rect.Bottom());
    }
  }
}

TEST_F(ComposeTest, InsetsAssCuesByTheirMargins) {
  const auto bare = umbra::player::AssParser::Parse(
      "[Script Info]\nPlayResX: 480\nPlayResY: 270\n"
      "[V4+ Styles]\nFormat: Name, Fontsize, Alignment, MarginL, MarginR, "
      "MarginV\nStyle: Default,20,7,0,0,0\nStyle: Inset,20,7,60,0,30\n"
      "[Events]\nFormat: Start,End,Style,Text\n"
      "Dialogue: 0:00:00.00,0:00:02.00,Default,Text\n"
      "Dialogue: 0:00:00.00,0:00:02.00,Inset,Text\n");
  ASSERT_EQ(bare.cues.size(), 2U);
  const auto plain = CaptionBoxes(Captions({bare.cues[0]}, 1000000));
  const auto inset = CaptionBoxes(Captions({bare.cues[1]}, 1000000));
  ASSERT_EQ(plain.size(), 1U);
  ASSERT_EQ(inset.size(), 1U);
  EXPECT_NEAR(inset[0].x - plain[0].x, 60.0F, 0.01F);
  EXPECT_NEAR(inset[0].y - plain[0].y, 30.0F, 0.01F);
}

TEST_F(ComposeTest, IsADeterministicFunctionOfItsInputs) {
  const DrawList first = Run(testing::Playing, 1.0F, 1234);
  const DrawList second = Run(testing::Playing, 1.0F, 1234);
  EXPECT_EQ(first, second);
  EXPECT_EQ(first.Describe(), second.Describe());
  EXPECT_FALSE(first.Empty());
}

TEST_F(ComposeTest, HiddenChromeDrawsNothing) {
  const DrawList list = Run(testing::Playing, 0.0F);
  EXPECT_TRUE(list.Empty());
}

TEST_F(ComposeTest, ChromeAlphaScalesEveryChromeColour) {
  const DrawList list = Run(testing::Playing, 0.5F);
  for (const DrawCommand& command : list.Commands()) {
    if (const auto* box = std::get_if<RoundedRectCommand>(&command)) {
      EXPECT_LE(box->fill.alpha, 0.5F + 1e-6F);
    }
  }
}

TEST_F(ComposeTest, PositionOffsetTranslatesCaptionGroupAndPreservesSpacing) {
  const std::vector cues = {PercentLineCue("A", 50), PercentLineCue("B", 50)};
  const Size viewport{480, 270};
  const auto baseline = CaptionBoxes(RunCaptions(cues, 500000, viewport));
  ASSERT_EQ(baseline.size(), 2U);

  penumbra::CaptionPreferences preferences;
  preferences.position_offset_percent = 10;
  const auto down =
      CaptionBoxes(RunCaptions(cues, 500000, viewport, preferences));
  ASSERT_EQ(down.size(), 2U);
  EXPECT_FLOAT_EQ(down[0].y - baseline[0].y, 27.0F);
  EXPECT_FLOAT_EQ(down[1].y - baseline[1].y, 27.0F);
  EXPECT_FLOAT_EQ(down[1].y - down[0].y, baseline[1].y - baseline[0].y);

  preferences.position_offset_percent = -10;
  const auto up =
      CaptionBoxes(RunCaptions(cues, 500000, viewport, preferences));
  ASSERT_EQ(up.size(), 2U);
  EXPECT_FLOAT_EQ(up[0].y - baseline[0].y, -27.0F);
  EXPECT_FLOAT_EQ(up[1].y - baseline[1].y, -27.0F);

  preferences.position_offset_percent = 0;
  const auto zero =
      CaptionBoxes(RunCaptions(cues, 500000, viewport, preferences));
  ASSERT_EQ(zero.size(), 2U);
  EXPECT_FLOAT_EQ(zero[0].y, baseline[0].y);
  EXPECT_FLOAT_EQ(zero[1].y, baseline[1].y);
}

TEST_F(ComposeTest, PositionOffsetClampsCaptionGroupToViewport) {
  const auto cue = PercentLineCue("A", 50);
  const Size viewport{480, 270};
  penumbra::CaptionPreferences preferences;
  preferences.position_offset_percent = 50;
  const auto down =
      CaptionBoxes(RunCaptions({cue}, 500000, viewport, preferences));
  ASSERT_EQ(down.size(), 1U);
  EXPECT_FLOAT_EQ(down[0].Bottom(), viewport.height);

  preferences.position_offset_percent = -50;
  const auto up =
      CaptionBoxes(RunCaptions({cue}, 500000, viewport, preferences));
  ASSERT_EQ(up.size(), 1U);
  EXPECT_FLOAT_EQ(up[0].y, 0.0F);
}

TEST_F(ComposeTest, PositionOffsetKeepsATallCaptionInsideTheViewport) {
  const auto cue = PercentLineCue("A", 90);
  const Size viewport{480, 20};
  const auto baseline = CaptionBoxes(RunCaptions({cue}, 500000, viewport));
  ASSERT_EQ(baseline.size(), 1U);
  EXPECT_FLOAT_EQ(baseline[0].y, 0.0F);
  EXPECT_FLOAT_EQ(baseline[0].height, viewport.height);

  penumbra::CaptionPreferences preferences;
  preferences.position_offset_percent = 10;
  const auto shifted =
      CaptionBoxes(RunCaptions({cue}, 500000, viewport, preferences));
  ASSERT_EQ(shifted.size(), 1U);
  EXPECT_EQ(shifted[0], baseline[0]);
}

TEST_F(ComposeTest, InvalidPositionOffsetsAreIgnoredAndLogged) {
  class CapturingSink final : public umbra::observability::Sink {
   public:
    void Write(const umbra::observability::LogRecord& record) override {
      messages.push_back(record.message);
    }
    std::vector<std::string> messages;
  };
  const auto cue = CaptionCue("A");
  const Size viewport{480, 270};
  const auto baseline = CaptionBoxes(RunCaptions({cue}, 500000, viewport));
  ASSERT_EQ(baseline.size(), 1U);
  const auto sink = std::make_shared<CapturingSink>();
  umbra::observability::SetSink(sink);
  penumbra::CaptionPreferences preferences;
  for (const int offset : {-51, 51, std::numeric_limits<int>::max()}) {
    preferences.position_offset_percent = offset;
    const auto boxes =
        CaptionBoxes(RunCaptions({cue}, 500000, viewport, preferences));
    EXPECT_EQ(boxes.size(), 1U);
    if (boxes.size() == 1U) {
      EXPECT_FLOAT_EQ(boxes[0].y, baseline[0].y);
    }
  }
  umbra::observability::SetSink(nullptr);
  EXPECT_TRUE(std::ranges::any_of(sink->messages, [](const auto& message) {
    return message == "Invalid caption position offset preference";
  }));
}

class CaptionControlsTest : public ComposeTest {
 protected:
  static constexpr Size kViewport{480, 270};

  static umbra::player::TextCue BottomCue(std::string text) {
    return CaptionCue(std::move(text));
  }

  Rect OnlyBox(const std::vector<umbra::player::TextCue>& cues, float alpha,
               const CaptionLayoutOptions& options = {},
               penumbra::CaptionPreferences preferences = {}) {
    const auto boxes = CaptionBoxes(RunCaptions(
        cues, 500000, kViewport, preferences, Rect{}, alpha, options));
    EXPECT_FALSE(boxes.empty());
    return boxes.empty() ? Rect{} : boxes.front();
  }
};

TEST_F(CaptionControlsTest, VisibleControlsMoveBottomCaptionsAboveTheBand) {
  const std::vector cues = {BottomCue("A")};
  const Rect hidden = OnlyBox(cues, 0);
  ASSERT_GT(hidden.Bottom(), layout_.band.y);
  const Rect shown = OnlyBox(cues, 1);
  EXPECT_LE(shown.Bottom(), layout_.band.y + 0.001F);
  EXPECT_FLOAT_EQ(shown.height, hidden.height);
  EXPECT_FLOAT_EQ(shown.x, hidden.x);
  EXPECT_LT(shown.y, hidden.y);
}

TEST_F(CaptionControlsTest, TheBandRemainsOccupiedUntilItsFadeFinishes) {
  const std::vector cues = {BottomCue("A")};
  const Rect hidden = OnlyBox(cues, 0);
  const Rect shown = OnlyBox(cues, 1);
  const Rect hiding = OnlyBox(cues, 0.5F);
  EXPECT_EQ(hiding, shown);
  EXPECT_EQ(OnlyBox(cues, 0), hidden);
  EXPECT_EQ(OnlyBox(cues, 1), shown);
}

TEST_F(CaptionControlsTest, CaptionsAvoidVisibleThemedSurfaces) {
  const std::vector cues{BottomCue("A")};
  const Rect home = OnlyBox(cues, 0);
  Layout surface_layout;
  surface_layout.viewport = kViewport;
  surface_layout.surfaces.push_back(
      {.area = home.Inflated(4), .surface = "test", .region = "bottom"});
  SurfaceStyle& surface = style_.surfaces["test"];
  FrameInput input;
  input.view_model = snapshot_.get();
  input.layout = &surface_layout;
  input.style = &style_;
  input.shaper = &Shaper();
  input.catalogue = &catalogue_;
  input.chrome_alpha = 1.0F;
  input.viewport = kViewport;
  input.captions = &cues;
  input.media_time_us = 500000;
  const auto place = [&] {
    const auto boxes = CaptionBoxes(Compose(input));
    EXPECT_FALSE(boxes.empty());
    return boxes.empty() ? Rect{} : boxes.front();
  };

  EXPECT_EQ(place(), home);
  surface.kind = umbra::theme::SurfaceKind::kSolid;
  surface.colour = {0, 0, 0, 1};
  const Rect moved = place();
  EXPECT_NE(moved, home);
  EXPECT_TRUE(moved.Intersected(surface_layout.surfaces.front().area).Empty());
  surface.colour.alpha = 0;
  EXPECT_EQ(place(), home);

  surface.kind = umbra::theme::SurfaceKind::kGlass;
  surface.tint = {0, 0, 0, 0};
  surface.fallback = {0, 0, 0, 1};
  EXPECT_EQ(place(), moved);
  surface.fallback.alpha = 0;
  EXPECT_EQ(place(), home);
  input.glass_surfaces = true;
  EXPECT_EQ(place(), moved);
}

TEST_F(CaptionControlsTest, AMenuMovesOnlyTheAuthoredCueItCovers) {
  constexpr Size kWideViewport{620, 270};
  const Layout menu = Compute(testing::MenuOpened, kWideViewport);
  ASSERT_TRUE(menu.menu.has_value());
  auto cue = PercentLineCue(
      "A", menu.menu->panel.Centre().y * 100 / kWideViewport.height);
  cue.position = menu.menu->panel.Centre().x * 100 / kWideViewport.width;
  const auto with_menu = [&](const umbra::player::TextCue& caption) {
    return CaptionBoxes(RunCaptions({caption}, 500000, kWideViewport, {}, {}, 1,
                                    {}, nullptr, testing::MenuOpened))
        .front();
  };
  const auto home_box = [&](const umbra::player::TextCue& caption) {
    return CaptionBoxes(RunCaptions({caption}, 500000, kWideViewport)).front();
  };
  const Rect home = home_box(cue);
  ASSERT_FALSE(home.Intersected(menu.menu->panel).Empty());
  EXPECT_TRUE(with_menu(cue).Intersected(menu.menu->panel).Empty());
  cue.position = 0;
  cue.position_alignment = "line-left";
  const Rect clear = home_box(cue);
  ASSERT_TRUE(clear.Intersected(menu.menu->panel).Empty());
  EXPECT_EQ(with_menu(cue), clear);
}

TEST_F(CaptionControlsTest, ACompactMenuCoversTheCaptionsAndChrome) {
  const auto draw = [&](const std::vector<umbra::player::TextCue>& cues) {
    return RunCaptions(cues, 500000, kViewport, {}, {}, 1, {}, nullptr,
                       testing::MenuOpened)
        .Describe();
  };
  EXPECT_EQ(draw({BottomCue("A")}), draw({}));
  EXPECT_TRUE(layout_.MenuCoversChrome());
}

TEST_F(CaptionControlsTest, ARegionWithoutASurfaceOccupiesTheBoundsOfItsParts) {
  constexpr Size kWide{960, 540};
  theme_layout_ = testing::ExampleLayout("harbour", "hybrid");
  const Layout layout = Compute(testing::LiveBehind, kWide);
  ASSERT_TRUE(layout.surfaces.empty());
  std::vector<Rect> parts;
  for (const ControlLayout& control : layout.controls) {
    if (control.region == "bottom") {
      parts.push_back(control.hit);
    }
  }
  if (layout.time_box.has_value() && layout.time_region == "bottom") {
    parts.push_back(*layout.time_box);
  }
  if (layout.secondary_time_box.has_value() &&
      layout.secondary_time_region == "bottom") {
    parts.push_back(*layout.secondary_time_box);
  }
  ASSERT_GE(parts.size(), 2U);
  std::ranges::sort(parts, {}, &Rect::x);
  Rect bounds;
  Rect gap;
  for (const Rect& part : parts) {
    if (!bounds.Empty() && part.x - bounds.Right() > gap.width) {
      gap = {bounds.Right(), bounds.y, part.x - bounds.Right(), bounds.height};
    }
    bounds = bounds.United(part);
  }
  ASSERT_GT(gap.width, 0.0F);
  auto cue = PercentLineCue("A", gap.Centre().y * 100 / kWide.height);
  cue.position = gap.Centre().x * 100 / kWide.width;
  const auto box = [&](float alpha) {
    return CaptionBoxes(RunCaptions({cue}, 500000, kWide, {}, {}, alpha, {},
                                    nullptr, testing::LiveBehind))
        .front();
  };
  const Rect home = box(0);
  ASSERT_FALSE(home.Intersected(bounds).Empty());
  ASSERT_TRUE(std::ranges::all_of(
      parts, [&](const Rect& part) { return home.Intersected(part).Empty(); }));
  const Rect shown = box(1);
  EXPECT_TRUE(shown.Intersected(bounds).Empty());
  EXPECT_FLOAT_EQ(shown.x, home.x);
  EXPECT_LT(shown.y, home.y);
}

TEST_F(CaptionControlsTest, AdjacentFlowCaptionsKeepTheirStackAboveTheBand) {
  const std::vector cues{BottomCue("First"), BottomCue("Second")};
  const auto hidden = CaptionBoxes(RunCaptions(cues, 500000, kViewport));
  const auto shown =
      CaptionBoxes(RunCaptions(cues, 500000, kViewport, {}, {}, 1));
  ASSERT_GE(hidden.size(), 2U);
  ASSERT_GE(shown.size(), 2U);
  EXPECT_LE(shown[0].Bottom(), layout_.band.y);
  EXPECT_GE(shown[0].y, shown[1].Bottom());
  EXPECT_FLOAT_EQ(shown[0].y - shown[1].y, hidden[0].y - hidden[1].y);
}

TEST_F(CaptionControlsTest, MovingForTheControlsOnlyTranslatesTheGlyphs) {
  const std::vector cues = {BottomCue("AB")};
  const auto glyphs = [&](float alpha) {
    std::vector<GlyphCommand> result;
    for (const DrawCommand& command :
         RunCaptions(cues, 500000, kViewport, {}, Rect{}, alpha, {})
             .Commands()) {
      if (const auto* glyph = std::get_if<GlyphCommand>(&command)) {
        result.push_back(*glyph);
      }
      if (result.size() == 2U) {
        break;
      }
    }
    return result;
  };
  const auto hidden = glyphs(0);
  const auto shown = glyphs(1);
  ASSERT_EQ(hidden.size(), 2U);
  ASSERT_EQ(shown.size(), 2U);
  const float delta = shown[0].origin.y - hidden[0].origin.y;
  EXPECT_LT(delta, 0.0F);
  for (std::size_t index = 0; index < hidden.size(); ++index) {
    EXPECT_EQ(shown[index].glyph, hidden[index].glyph);
    EXPECT_FLOAT_EQ(shown[index].font_size, hidden[index].font_size);
    EXPECT_FLOAT_EQ(shown[index].origin.x, hidden[index].origin.x);
    EXPECT_FLOAT_EQ(shown[index].origin.y - hidden[index].origin.y, delta);
  }
}

TEST_F(CaptionControlsTest, MovingForTheControlsRasterisesNoFurtherGlyphs) {
  if (LUX_TRACE_ENABLED == 0) {
    GTEST_SKIP() << "Tracing is compiled out";
  }
  const std::shared_ptr<const FontFace> face =
      *FontFace::Create(EmbeddedFontData());
  const std::shared_ptr<UiOverlayBuilder> builder =
      *UiOverlayBuilder::Create(face);
  const std::vector cues = {BottomCue("AB")};
  const std::vector<umbra::player::TextCue> no_cues;
  CaptionMotions motions;
  layout_ = Compute(testing::Playing, kViewport);
  FrameInput input;
  input.view_model = snapshot_.get();
  input.layout = &layout_;
  input.style = &style_;
  input.shaper = &Shaper();
  input.catalogue = &catalogue_;
  input.viewport = kViewport;
  input.media_time_us = 500000;
  input.caption_motions = &motions;
  const auto draw = [&](const std::vector<umbra::player::TextCue>& captions,
                        float chrome_alpha) {
    input.captions = &captions;
    input.chrome_alpha = chrome_alpha;
    DrawList list = Compose(input);
    std::optional<float> baseline;
    for (const DrawCommand& command : list.Commands()) {
      if (const auto* glyph = std::get_if<GlyphCommand>(&command)) {
        baseline = glyph->origin.y;
        break;
      }
    }
    builder->SetDrawList(std::move(list));
    EXPECT_TRUE(builder
                    ->BuildOverlay({.pixels = {.width = 480, .height = 270},
                                    .pixel_density = 1.0F})
                    .ok());
    EXPECT_TRUE(baseline.has_value());
    return baseline.value_or(0.0F);
  };
  const auto rasterisations = [] {
    return std::ranges::count_if(
        umbra::observability::DumpTrace(),
        [](const umbra::observability::TraceEvent& event) {
          return std::string_view(event.name) == "glyph_rasterise";
        });
  };
  const std::uint32_t previous_mask =
      umbra::observability::GetTraceCategoryMask();
  umbra::observability::SetTraceCategoryMask(
      umbra::observability::CategoryBit(umbra::observability::Category::kText));

  draw(no_cues, 1.0F);
  umbra::observability::ClearTrace();
  const float home = draw(cues, 0.0F);
  EXPECT_EQ(rasterisations(), 2);
  umbra::observability::ClearTrace();

  constexpr std::int64_t kFrameUs = 16000;
  constexpr int kFramesPerPhase = 30;
  std::vector<float> shown;
  for (int frame = 0; frame < kFramesPerPhase; ++frame) {
    input.now_us += kFrameUs;
    shown.push_back(draw(cues, 1.0F));
  }
  std::vector<float> returned;
  for (const float chrome_alpha : {0.75F, 0.5F, 0.25F}) {
    input.now_us += kFrameUs;
    EXPECT_FLOAT_EQ(draw(cues, chrome_alpha), shown.back());
  }
  for (int frame = 0; frame < kFramesPerPhase; ++frame) {
    input.now_us += kFrameUs;
    returned.push_back(draw(cues, 0.0F));
  }
  const auto between = [&](float baseline) {
    return baseline > shown.back() && baseline < home;
  };

  EXPECT_LT(shown.back(), home);
  EXPECT_TRUE(std::ranges::any_of(shown, between));
  EXPECT_TRUE(std::ranges::any_of(returned, between));
  EXPECT_FLOAT_EQ(returned.back(), home);
  EXPECT_FALSE(motions.active);
  EXPECT_EQ(rasterisations(), 0);
  umbra::observability::SetTraceCategoryMask(previous_mask);
  umbra::observability::ClearTrace();
}

TEST_F(CaptionControlsTest, AvoidanceCanBeDisabled) {
  const std::vector cues = {BottomCue("A")};
  const Rect hidden = OnlyBox(cues, 0);
  CaptionLayoutOptions options;
  options.avoid_controls = false;
  EXPECT_EQ(OnlyBox(cues, 1, options), hidden);
  EXPECT_EQ(OnlyBox(cues, 0.5F, options), hidden);
}

TEST_F(CaptionControlsTest, CaptionsAboveTheBandDoNotMove) {
  const std::vector cues = {PercentLineCue("A", 10)};
  const Rect hidden = OnlyBox(cues, 0);
  ASSERT_LT(hidden.Bottom(), layout_.band.y);
  EXPECT_EQ(OnlyBox(cues, 1), hidden);
}

TEST_F(CaptionControlsTest, PositionOffsetCannotPushCaptionsIntoTheControls) {
  penumbra::CaptionPreferences preferences;
  preferences.position_offset_percent = 50;
  const std::vector cues = {BottomCue("A")};
  const Rect shown = OnlyBox(cues, 1, {}, preferences);
  EXPECT_LE(shown.Bottom(), layout_.band.y + 0.001F);
  CaptionLayoutOptions options;
  options.avoid_controls = false;
  EXPECT_GT(OnlyBox(cues, 1, options, preferences).Bottom(), layout_.band.y);
}

TEST_F(CaptionControlsTest, PositionedCaptionsAvoidTheBandInsideTheVideoRect) {
  const auto parsed = umbra::player::AssParser::Parse(
      "[Script Info]\nPlayResX: 480\nPlayResY: 270\n"
      "[Events]\nFormat: Start,End,Text\n"
      "Dialogue: 0:00:00.00,0:00:10.00,{\\an2\\pos(240,268)}Low\n");
  ASSERT_EQ(parsed.cues.size(), 1U);
  const Rect video{0, 0, 480, 270};
  const auto place = [&](float alpha) {
    const auto boxes = CaptionBoxes(
        RunCaptions(parsed.cues, 500000, kViewport, {}, video, alpha, {}));
    EXPECT_FALSE(boxes.empty());
    return boxes.empty() ? Rect{} : boxes.front();
  };
  const Rect hidden = place(0);
  ASSERT_GT(hidden.Bottom(), layout_.band.y);
  EXPECT_LE(place(1).Bottom(), layout_.band.y + 0.001F);
  EXPECT_EQ(place(0), hidden);
}

TEST_F(CaptionControlsTest, SafeAreaKeepsCaptionsInsideTheCentredFraction) {
  const std::vector cues = {BottomCue("A")};
  CaptionLayoutOptions options;
  options.safe_area_percent = 80;
  const Rect box = OnlyBox(cues, 0, options);
  EXPECT_LE(box.Bottom(), (kViewport.height * 0.9F) + 0.001F);
  EXPECT_GE(box.x, (kViewport.width * 0.1F) - 0.001F);
  EXPECT_LE(box.Right(), (kViewport.width * 0.9F) + 0.001F);
  EXPECT_GT(OnlyBox(cues, 0).Bottom(), box.Bottom());
}

TEST_F(CaptionControlsTest, SafeAreaPercentIsClampedToItsRange) {
  const std::vector cues = {BottomCue("A")};
  CaptionLayoutOptions options;
  options.safe_area_percent = 10;
  const Rect tight = OnlyBox(cues, 0, options);
  options.safe_area_percent = 80;
  EXPECT_EQ(OnlyBox(cues, 0, options), tight);
  options.safe_area_percent = 500;
  EXPECT_EQ(OnlyBox(cues, 0, options), OnlyBox(cues, 0));
}

TEST_F(ComposeTest, AvoidsActiveCaptionOverlapsAndKeepsCueIdentity) {
  auto inactive = CaptionCue("X");
  inactive.start_time = 2;
  inactive.end_time = 3;
  const std::vector cues = {inactive, CaptionCue("A"), CaptionCue("B")};

  const DrawList list = RunCaptions(cues, 500000, Size{480, 270});
  const DrawList repeated = RunCaptions(cues, 500000, Size{480, 270});
  EXPECT_EQ(list, repeated);

  const std::vector<Rect> boxes = CaptionBoxes(list);
  ASSERT_EQ(boxes.size(), 2U);
  const Style style = style_;
  EXPECT_FLOAT_EQ(boxes[0].x, (480.0F - boxes[0].width) / 2.0F);
  EXPECT_FLOAT_EQ(boxes[0].Bottom(), 270.0F);
  EXPECT_FLOAT_EQ(boxes[1].Bottom(), boxes[0].y);
  EXPECT_FLOAT_EQ(boxes[0].height,
                  style.font_caption + (2 * CaptionPaddingPx(style)));

  std::vector<std::uint32_t> glyphs;
  for (const DrawCommand& command : list.Commands()) {
    if (const auto* glyph = std::get_if<GlyphCommand>(&command)) {
      glyphs.push_back(glyph->glyph);
    }
  }
  ASSERT_EQ(glyphs.size(), 2U);
  EXPECT_EQ(
      glyphs[0],
      Shaper().Shape("A", TextDirection::kLeftToRight).glyphs.front().glyph);
  EXPECT_EQ(
      glyphs[1],
      Shaper().Shape("B", TextDirection::kLeftToRight).glyphs.front().glyph);
}

TEST_F(ComposeTest, CaptionsWithoutALineSitOnTheLastLineAndAreCentred) {
  const DrawList list = RunCaptions({CaptionCue("A")}, 500000, Size{480, 270});
  const std::vector<Rect> boxes = CaptionBoxes(list);
  ASSERT_EQ(boxes.size(), 1U);
  EXPECT_LT(boxes[0].width, 480.0F);
  EXPECT_FLOAT_EQ(boxes[0].Centre().x, 240.0F);
  EXPECT_FLOAT_EQ(boxes[0].Bottom(), 270.0F);
}

TEST_F(ComposeTest, PercentageCaptionsTallerThanTheViewportAreClampedToIt) {
  Compute(testing::Playing, Size{480, 270});
  const Style style = style_;
  for (const float scale : {1.0F, 2.0F}) {
    penumbra::CaptionPreferences preferences;
    preferences.font_size_scale = scale;
    const Size viewport{480, style.font_caption * scale / 2};
    const auto boxes = CaptionBoxes(
        RunCaptions({PercentLineCue("A", 90)}, 500000, viewport, preferences));
    ASSERT_EQ(boxes.size(), 1U);
    EXPECT_FLOAT_EQ(boxes[0].y, 0.0F);
    EXPECT_FLOAT_EQ(boxes[0].height, viewport.height);
  }
}

TEST_F(ComposeTest, ShowsATallSnappedWebVttCueAfterTheViewportGrows) {
  const auto webvtt = umbra::player::WebVttParser::Parse(
      "WEBVTT\n\n00:00.000 --> 00:02.000 line:-1\nA\nB\n");
  ASSERT_EQ(webvtt.cues.size(), 1U);
  const Style style = testing::ThemeStyle();
  const float step = style.font_caption + (2 * CaptionPaddingPx(style));
  constexpr float kWidth = 480.0F;
  EXPECT_TRUE(RunCaptions(webvtt.cues, 500000, Size{kWidth, step}).Empty());
  const auto boxes =
      CaptionBoxes(RunCaptions(webvtt.cues, 500000, Size{kWidth, 3 * step}));
  ASSERT_EQ(boxes.size(), 1U);
  EXPECT_NEAR(boxes[0].y, step, 1.0F);
  EXPECT_FLOAT_EQ(boxes[0].height,
                  (2 * style.font_caption) + (2 * CaptionPaddingPx(style)));
}

TEST_F(ComposeTest, ResolvedPreferencesRestyleAndHideCaptions) {
  umbra::settings::Store store(umbra::settings::GetRegistry(),
                               umbra::settings::Platform::kMacos);
  auto cue = CaptionCue("A");
  cue.runs.front().font_size = 20;
  cue.runs.front().has_foreground_color = true;
  cue.runs.front().foreground_argb = 0x80402010;
  const std::vector cues = {cue, cue};
  const Size viewport{480, 270};
  const auto baseline = RunCaptions(cues, 500000, viewport);
  const auto& base_box = std::get<RoundedRectCommand>(baseline.Commands()[0]);
  const auto& base_glyph = std::get<GlyphCommand>(baseline.Commands()[2]);
  EXPECT_FLOAT_EQ(base_glyph.font_size, 20);
  EXPECT_FLOAT_EQ(base_glyph.color.red, 64.0F / 255.0F);
  EXPECT_NEAR(base_glyph.color.alpha, 128.0F / 255.0F, 2e-5F);

  penumbra::CaptionPreferences platform;
  platform.font_size_scale = 1.5;
  platform.text_color =
      penumbra::CaptionColor{.red = 255, .green = 0, .blue = 0};
  platform.background_opacity = 0.25;
  ASSERT_TRUE(store
                  .Set(umbra::settings::Layer::kUser,
                       umbra::settings::kTextTextOpacityPercent,
                       std::int64_t{0})
                  .ok());
  ASSERT_TRUE(store
                  .Set(umbra::settings::Layer::kUser,
                       umbra::settings::kTextTextColour, std::string("#00FF80"))
                  .ok());
  const auto resolved =
      umbra::text::ResolveCaptionPreferences(store.TakeSnapshot(), platform);
  const auto changed = RunCaptions(cues, 500000, viewport, resolved);
  const auto& box = std::get<RoundedRectCommand>(changed.Commands()[0]);
  const auto& glyph = std::get<GlyphCommand>(changed.Commands()[2]);
  EXPECT_FLOAT_EQ(box.rect.height, base_box.rect.height * 1.5F);
  EXPECT_EQ(box.fill.red, base_box.fill.red);
  EXPECT_EQ(box.fill.green, base_box.fill.green);
  EXPECT_EQ(box.fill.blue, base_box.fill.blue);
  EXPECT_FLOAT_EQ(box.fill.alpha, 0.25F);
  EXPECT_FLOAT_EQ(glyph.font_size, 30);
  EXPECT_EQ(glyph.color, (Rgba{0, 1, 128.0F / 255.0F, 0}));
  const auto boxes = CaptionBoxes(changed);
  ASSERT_EQ(boxes.size(), 2U);
  EXPECT_LE(boxes[1].Bottom(), boxes[0].y);

  ASSERT_TRUE(store
                  .Set(umbra::settings::Layer::kUser,
                       umbra::settings::kTextEnabled, false)
                  .ok());
  EXPECT_TRUE(RunCaptions(cues, 500000, viewport,
                          umbra::text::ResolveCaptionPreferences(
                              store.TakeSnapshot(), platform))
                  .Empty());
  ASSERT_TRUE(store
                  .Set(umbra::settings::Layer::kUser,
                       umbra::settings::kTextEnabled, true)
                  .ok());
  ASSERT_TRUE(store
                  .Set(umbra::settings::Layer::kUser,
                       umbra::settings::kTextStyleSource,
                       umbra::settings::TextStyleSource::kSettings)
                  .ok());
  const auto settings_only = RunCaptions(
      cues, 500000, viewport,
      umbra::text::ResolveCaptionPreferences(store.TakeSnapshot(), platform));
  EXPECT_FLOAT_EQ(std::get<GlyphCommand>(settings_only.Commands()[2]).font_size,
                  20);
  EXPECT_EQ(std::get<RoundedRectCommand>(settings_only.Commands()[0]).fill,
            base_box.fill);
}

TEST_F(ComposeTest, CaptionColourAndOpacityOverrideIndependently) {
  auto cue = CaptionCue("A");
  cue.runs.front().has_foreground_color = true;
  cue.runs.front().foreground_argb = 0x80402010;
  const auto original = RunCaptions({cue}, 500000, Size{480, 270});
  penumbra::CaptionPreferences preferences;
  preferences.text_opacity = 1;
  preferences.background_color =
      penumbra::CaptionColor{.red = 3, .green = 6, .blue = 9};
  const auto changed = RunCaptions({cue}, 500000, Size{480, 270}, preferences);
  const auto original_glyph = std::get<GlyphCommand>(original.Commands()[1]);
  const auto glyph = std::get<GlyphCommand>(changed.Commands()[1]);
  EXPECT_FLOAT_EQ(glyph.color.red, original_glyph.color.red);
  EXPECT_FLOAT_EQ(glyph.color.green, original_glyph.color.green);
  EXPECT_FLOAT_EQ(glyph.color.blue, original_glyph.color.blue);
  EXPECT_FLOAT_EQ(glyph.color.alpha, 1);
  const auto box = std::get<RoundedRectCommand>(changed.Commands()[0]);
  EXPECT_FLOAT_EQ(box.fill.red, 3.0F / 255.0F);
  EXPECT_FLOAT_EQ(box.fill.green, 6.0F / 255.0F);
  EXPECT_FLOAT_EQ(box.fill.blue, 9.0F / 255.0F);
  EXPECT_FLOAT_EQ(
      box.fill.alpha,
      std::get<RoundedRectCommand>(original.Commands()[0]).fill.alpha);

  preferences = {};
  preferences.text_color =
      penumbra::CaptionColor{.red = 1, .green = 2, .blue = 3};
  preferences.background_opacity = 0;
  const auto swapped = RunCaptions({cue}, 500000, Size{480, 270}, preferences);
  const auto swapped_glyph = std::get<GlyphCommand>(swapped.Commands()[1]);
  EXPECT_FLOAT_EQ(swapped_glyph.color.red, 1.0F / 255.0F);
  EXPECT_FLOAT_EQ(swapped_glyph.color.alpha, original_glyph.color.alpha);
  EXPECT_FLOAT_EQ(
      std::get<RoundedRectCommand>(swapped.Commands()[0]).fill.alpha, 0);
}

std::vector<GlyphCommand> GlyphsOf(const DrawList& list) {
  std::vector<GlyphCommand> glyphs;
  for (const DrawCommand& command : list.Commands()) {
    if (const auto* glyph = std::get_if<GlyphCommand>(&command)) {
      glyphs.push_back(*glyph);
    }
  }
  return glyphs;
}

TEST_F(ComposeTest, PreservesLatinGlyphOrderInRightToLeftWebVttCues) {
  const ShapedText latin = Shaper().Shape("abc", TextDirection::kLeftToRight);
  ASSERT_EQ(latin.glyphs.size(), 3U);
  for (const std::string_view text : {"&rlm;<b>abc</b>", "&rlm;abc"}) {
    SCOPED_TRACE(text);
    std::string document = "WEBVTT\n\n00:00.000 --> 00:02.000 align:start\n";
    document.append(text);
    document += '\n';
    const auto parsed = umbra::player::WebVttParser::Parse(document);
    ASSERT_EQ(parsed.cues.size(), 1U);
    const DrawList list = Captions(parsed.cues, 1000000);
    const auto boxes = CaptionBoxes(list);
    ASSERT_EQ(boxes.size(), 1U);
    EXPECT_FLOAT_EQ(boxes[0].Right(), 240.0F);
    const auto glyphs = GlyphsOf(list);
    ASSERT_GE(glyphs.size(), latin.glyphs.size());
    for (std::size_t i = 0; i < latin.glyphs.size(); ++i) {
      EXPECT_EQ(glyphs[i].glyph, latin.glyphs[i].glyph);
    }
  }
}

TEST_F(ComposeTest, PreservesLatinGlyphOrderAfterHebrewInOneWebVttRun) {
  const auto parsed = umbra::player::WebVttParser::Parse(
      "WEBVTT\n\n00:00.000 --> 00:02.000 align:start\nשלום abc\n");
  ASSERT_EQ(parsed.cues.size(), 1U);
  ASSERT_EQ(parsed.cues[0].runs.size(), 1U);
  const auto glyphs = GlyphsOf(Captions(parsed.cues, 1000000));
  const auto latin = Shaper().Shape("abc", TextDirection::kLeftToRight);
  ASSERT_EQ(latin.glyphs.size(), 3U);
  const auto match = std::ranges::search(
      glyphs, latin.glyphs, {}, &GlyphCommand::glyph, &ShapedGlyph::glyph);
  ASSERT_FALSE(match.empty());
  EXPECT_EQ(match.begin(), glyphs.begin());
}

TEST_F(ComposeTest, WrapsMixedWebVttTextBeforeReorderingItsStyledSpans) {
  const auto parsed = umbra::player::WebVttParser::Parse(
      "WEBVTT\n\n00:00.000 --> 00:02.000 align:start size:20%\n"
      "שלוםשלוםשלוםשלוםשלוםשלום abc <b>de</b>f\n");
  ASSERT_EQ(parsed.cues.size(), 1U);
  const auto glyphs = GlyphsOf(Captions(parsed.cues, 1000000));
  const auto latin = Shaper().Shape("abc def", TextDirection::kLeftToRight);
  ASSERT_GT(glyphs.size(), latin.glyphs.size());
  const auto second_line = std::span(glyphs).last(latin.glyphs.size());
  EXPECT_GT(second_line.front().origin.y, glyphs.front().origin.y);
  for (std::size_t i = 0; i < latin.glyphs.size(); ++i) {
    EXPECT_EQ(second_line[i].glyph, latin.glyphs[i].glyph);
    EXPECT_EQ(second_line[i].origin.y, second_line.front().origin.y);
  }
}

TEST_F(ComposeTest, PreservesCjkGlyphOrderAndStylesAcrossLineWraps) {
  const auto parsed = umbra::player::WebVttParser::Parse(
      "WEBVTT\n\n00:00.000 --> 00:02.000 size:12%\n"
      "<b>日本</b><i>語テ</i>スト日本語テスト\n");
  ASSERT_EQ(parsed.cues.size(), 1U);
  const auto glyphs = GlyphsOf(Captions(parsed.cues, 1000000));
  ASSERT_EQ(glyphs.size(), 12U);
  std::set<float> baselines;
  for (std::size_t i = 0; i < glyphs.size(); ++i) {
    baselines.insert(glyphs[i].origin.y);
    if (i > 0 && glyphs[i].origin.y == glyphs[i - 1].origin.y) {
      EXPECT_GT(glyphs[i].origin.x, glyphs[i - 1].origin.x);
    }
    if (i < 2) {
      EXPECT_EQ(glyphs[i].style, (GlyphStyle{.bold = true, .italic = false}));
    } else if (i < 4) {
      EXPECT_EQ(glyphs[i].style, (GlyphStyle{.bold = false, .italic = true}));
    } else {
      EXPECT_EQ(glyphs[i].style, (GlyphStyle{.bold = false, .italic = false}));
    }
  }
  EXPECT_GT(baselines.size(), 1U);
}

TEST_F(ComposeTest, OrdersMixedBidiAndCjkRunsVisually) {
  const auto latin = Shaper().Shape("English", TextDirection::kLeftToRight);
  ASSERT_EQ(latin.glyphs.size(), 7U);
  const auto check_order = [&](std::string_view text, bool rtl_base) {
    SCOPED_TRACE(text);
    std::string document = "WEBVTT\n\n00:00.000 --> 00:02.000\n";
    document.append(text);
    document += '\n';
    const auto parsed = umbra::player::WebVttParser::Parse(document);
    ASSERT_EQ(parsed.cues.size(), 1U);
    const auto glyphs = GlyphsOf(Captions(parsed.cues, 1000000));
    const auto match = std::ranges::search(
        glyphs, latin.glyphs, {}, &GlyphCommand::glyph, &ShapedGlyph::glyph);
    ASSERT_FALSE(match.empty());
    ASSERT_GE(glyphs.size(), latin.glyphs.size() + 3U);
    const auto cjk =
        rtl_base ? std::span(glyphs).first(3) : std::span(glyphs).last(3);
    for (std::size_t i = 1; i < cjk.size(); ++i) {
      EXPECT_GT(cjk[i].origin.x, cjk[i - 1].origin.x);
    }
    if (rtl_base) {
      EXPECT_GT(match.begin() - glyphs.begin(), 3);
      EXPECT_GT(match.front().origin.x, cjk.back().origin.x);
    } else {
      EXPECT_EQ(match.begin(), glyphs.begin());
      EXPECT_LT(match.back().origin.x, cjk.front().origin.x);
    }
  };
  check_order("English שלום 日本語", false);
  check_order("&rlm;English שלום 日本語", true);
}

TEST_F(ComposeTest, EdgeStylesDrawOffsetCopiesBeforeTheGlyphs) {
  struct Case {
    penumbra::CaptionEdgeStyle edge;
    std::size_t layers;
  };
  const auto cue = CaptionCue("A");
  const auto plain = GlyphsOf(RunCaptions({cue}, 500000, Size{480, 270}));
  ASSERT_EQ(plain.size(), 1U);
  for (const Case& test_case :
       {Case{.edge = penumbra::CaptionEdgeStyle::kNone, .layers = 0},
        Case{.edge = penumbra::CaptionEdgeStyle::kUniform, .layers = 8},
        Case{.edge = penumbra::CaptionEdgeStyle::kDropShadow, .layers = 1},
        Case{.edge = penumbra::CaptionEdgeStyle::kRaised, .layers = 2},
        Case{.edge = penumbra::CaptionEdgeStyle::kDepressed, .layers = 2}}) {
    penumbra::CaptionPreferences preferences;
    preferences.edge_style = test_case.edge;
    const auto glyphs =
        GlyphsOf(RunCaptions({cue}, 500000, Size{480, 270}, preferences));
    ASSERT_EQ(glyphs.size(), test_case.layers + 1)
        << static_cast<int>(test_case.edge);
    EXPECT_EQ(glyphs.back(), plain.front());
    for (std::size_t layer = 0; layer < test_case.layers; ++layer) {
      EXPECT_EQ(glyphs[layer].glyph, plain.front().glyph);
      EXPECT_NE(glyphs[layer].origin, plain.front().origin);
    }
  }
}

TEST_F(ComposeTest, EdgeColoursFollowTheTokensAndTheTextOpacity) {
  const auto cue = CaptionCue("A");
  penumbra::CaptionPreferences preferences;
  preferences.text_opacity = 0.5;
  preferences.edge_style = penumbra::CaptionEdgeStyle::kRaised;
  const auto raised =
      GlyphsOf(RunCaptions({cue}, 500000, Size{480, 270}, preferences));
  const Style style = style_;
  ASSERT_EQ(raised.size(), 3U);
  EXPECT_FLOAT_EQ(raised[0].color.red, style.text_primary.red);
  EXPECT_FLOAT_EQ(raised[1].color.red, style.scrim.red);
  EXPECT_FLOAT_EQ(raised[0].color.alpha, 0.5F);
  EXPECT_FLOAT_EQ(raised[1].color.alpha, 0.5F);
  EXPECT_LT(raised[0].origin.x, raised[2].origin.x);
  EXPECT_GT(raised[1].origin.x, raised[2].origin.x);
  preferences.edge_style = penumbra::CaptionEdgeStyle::kDepressed;
  const auto depressed =
      GlyphsOf(RunCaptions({cue}, 500000, Size{480, 270}, preferences));
  ASSERT_EQ(depressed.size(), 3U);
  EXPECT_FLOAT_EQ(depressed[0].color.red, style.scrim.red);
  EXPECT_FLOAT_EQ(depressed[1].color.red, style.text_primary.red);
}

TEST_F(ComposeTest, WindowPreferencesPaintABoxBehindTheCaptionBackground) {
  const auto cue = CaptionCue("A");
  const auto original = RunCaptions({cue}, 500000, Size{480, 270});
  ASSERT_EQ(CaptionBoxes(original).size(), 1U);

  penumbra::CaptionPreferences preferences;
  preferences.window_color =
      penumbra::CaptionColor{.red = 51, .green = 102, .blue = 153};
  EXPECT_EQ(RunCaptions({cue}, 500000, Size{480, 270}, preferences), original);

  preferences.window_opacity = 0;
  EXPECT_EQ(RunCaptions({cue}, 500000, Size{480, 270}, preferences), original);

  preferences.window_opacity = 0.5;
  const auto windowed = RunCaptions({cue}, 500000, Size{480, 270}, preferences);
  ASSERT_EQ(windowed.Commands().size(), original.Commands().size() + 1);
  const auto window = std::get<RoundedRectCommand>(windowed.Commands()[0]);
  const auto background = std::get<RoundedRectCommand>(windowed.Commands()[1]);
  EXPECT_EQ(background, std::get<RoundedRectCommand>(original.Commands()[0]));
  EXPECT_FLOAT_EQ(window.fill.red, 51.0F / 255.0F);
  EXPECT_FLOAT_EQ(window.fill.green, 102.0F / 255.0F);
  EXPECT_FLOAT_EQ(window.fill.blue, 153.0F / 255.0F);
  EXPECT_FLOAT_EQ(window.fill.alpha, 0.5F);
  EXPECT_LT(window.rect.x, background.rect.x);
  EXPECT_LT(window.rect.y, background.rect.y);
  EXPECT_GT(window.rect.Right(), background.rect.Right());
  EXPECT_GT(window.rect.Bottom(), background.rect.Bottom());
}

TEST_F(ComposeTest, WindowOpacityAloneUsesTheScrimColour) {
  const auto cue = CaptionCue("A");
  penumbra::CaptionPreferences preferences;
  preferences.window_opacity = 1;
  const auto list = RunCaptions({cue}, 500000, Size{480, 270}, preferences);
  const auto window = std::get<RoundedRectCommand>(list.Commands()[0]);
  const Style style = style_;
  EXPECT_FLOAT_EQ(window.fill.red, style.scrim.red);
  EXPECT_FLOAT_EQ(window.fill.green, style.scrim.green);
  EXPECT_FLOAT_EQ(window.fill.blue, style.scrim.blue);
  EXPECT_FLOAT_EQ(window.fill.alpha, 1.0F);
}

TEST_F(ComposeTest, RejectsAndLogsInvalidAndUnsafePreferences) {
  class CapturingSink final : public umbra::observability::Sink {
   public:
    void Write(const umbra::observability::LogRecord& record) override {
      messages.push_back(record.message);
    }
    std::vector<std::string> messages;
  };
  const auto sink = std::make_shared<CapturingSink>();
  umbra::observability::SetSink(sink);
  const auto cue = CaptionCue("A");
  const auto original = RunCaptions({cue}, 500000, Size{480, 270});
  for (const double value :
       {0.0, -1.0, std::numeric_limits<double>::quiet_NaN(),
        std::numeric_limits<double>::infinity(), 1e200}) {
    penumbra::CaptionPreferences preferences;
    preferences.font_size_scale = value;
    preferences.text_opacity = value;
    if (value == 0) {
      preferences.text_opacity = -1;
    }
    EXPECT_EQ(RunCaptions({cue}, 500000, Size{480, 270}, preferences),
              original);
  }
  umbra::observability::SetSink(nullptr);
  EXPECT_TRUE(std::ranges::any_of(sink->messages, [](const auto& message) {
    return message == "Invalid or unsupported caption font size scale";
  }));
  EXPECT_TRUE(std::ranges::any_of(sink->messages, [](const auto& message) {
    return message == "Invalid caption opacity preference";
  }));
  penumbra::CaptionPreferences supported;
  supported.font_size_scale = 4;
  const auto enlarged = RunCaptions({cue}, 500000, Size{480, 270}, supported);
  EXPECT_FLOAT_EQ(std::get<GlyphCommand>(enlarged.Commands()[1]).font_size,
                  std::get<GlyphCommand>(original.Commands()[1]).font_size * 4);
  auto oversized = cue;
  oversized.runs.front().font_size = std::numeric_limits<double>::max();
  const auto skipped =
      RunCaptions({oversized}, 500000, Size{480, 270}, supported);
  EXPECT_EQ(skipped.Size(), 1U);
}

TEST_F(ComposeTest, UsesSafeDefaultsForNonFiniteCueCoordinates) {
  for (const double value : {std::numeric_limits<double>::quiet_NaN(),
                             std::numeric_limits<double>::infinity(),
                             -std::numeric_limits<double>::infinity()}) {
    for (const bool snap : {true, false}) {
      auto cue = CaptionCue("A");
      cue.position = value;
      cue.size = value;
      cue.line = value;
      cue.line_auto = false;
      cue.snap_to_lines = snap;
      const DrawList list = RunCaptions({cue}, 500000, Size{480, 270});
      const std::vector<Rect> boxes = CaptionBoxes(list);
      ASSERT_EQ(boxes.size(), 1U);
      EXPECT_FLOAT_EQ(boxes[0].Centre().x, 240.0F);
      EXPECT_LE(boxes[0].width, 480.0F);
      EXPECT_GE(boxes[0].y, 0.0F);
      EXPECT_LE(boxes[0].Bottom(), 270.0F);
    }
  }
}

TEST_F(ComposeTest, WrapsLongTextWithinTheCueSize) {
  auto cue = CaptionCue(
      "A caption long enough to extend beyond the narrow cue box at the edge");
  cue.size = 25;
  const DrawList list = RunCaptions({cue}, 500000, Size{480, 270});
  const std::vector<Rect> boxes = CaptionBoxes(list);
  ASSERT_EQ(boxes.size(), 1U);
  EXPECT_LE(boxes[0].width, 120.0F);
  const Style style = style_;
  EXPECT_GT(boxes[0].height, 2 * style.font_caption);
  EXPECT_LE(boxes[0].Bottom(), 270.0F);
  EXPECT_LT(270.0F - boxes[0].Bottom(),
            style.font_caption + (2 * CaptionPaddingPx(style)));
  std::set<float> baselines;
  for (const DrawCommand& command : list.Commands()) {
    if (const auto* glyph = std::get_if<GlyphCommand>(&command)) {
      EXPECT_GE(glyph->origin.x, boxes[0].x);
      EXPECT_LE(glyph->origin.x, boxes[0].Right());
      baselines.insert(glyph->origin.y);
    } else {
      EXPECT_FALSE(std::holds_alternative<PushClipCommand>(command));
    }
  }
  EXPECT_GE(baselines.size(), 3U);
}

TEST_F(ComposeTest, KeepsDifferentCaptionRegionsIndependent) {
  auto first = CaptionCue("A");
  auto second = CaptionCue("B");
  first.region = "first";
  second.region = "second";
  const std::vector cues = {first, second};

  const DrawList list = RunCaptions(cues, 500000, Size{480, 270});
  const std::vector<Rect> boxes = CaptionBoxes(list);
  ASSERT_EQ(boxes.size(), 2U);
  EXPECT_FLOAT_EQ(boxes[0].y, boxes[1].y);
}

TEST_F(ComposeTest, TheSeekThumbFollowsTheExtrapolatedPlayhead) {
  Compute(testing::Playing, Size{480, 270});
  const std::int64_t base = snapshot_->seek_bar.playhead.anchor_us;
  EXPECT_EQ(ExtrapolatedPosition(snapshot_->seek_bar, base), 228'000'000);
  EXPECT_EQ(ExtrapolatedPosition(snapshot_->seek_bar, base + 2'000'000),
            230'000'000);
  EXPECT_EQ(ExtrapolatedPosition(snapshot_->seek_bar, base + 900'000'000'000),
            600'000'000);
  EXPECT_NEAR(PlayheadFraction(snapshot_->seek_bar, 300'000'000), 0.5, 1e-9);
}

TEST(PlayheadFractionTest, GrowingLiveFillRespectsTheEdgeAndScrubPreview) {
  umbra::ui::SeekBarSection seek_bar;
  seek_bar.live = true;
  seek_bar.window_end_us = 120'000'000;
  EXPECT_DOUBLE_EQ(PlayheadFraction(seek_bar, 60'000'000), 0.5);
  seek_bar.window_end_us = 240'000'000;
  EXPECT_DOUBLE_EQ(PlayheadFraction(seek_bar, 60'000'000), 0.25);
  seek_bar.at_live_edge = true;
  EXPECT_DOUBLE_EQ(PlayheadFraction(seek_bar, 232'000'000), 1);
  seek_bar.scrub =
      umbra::ui::ScrubPreview{.fraction = 0.75, .position_us = 180'000'000};
  EXPECT_DOUBLE_EQ(PlayheadFraction(seek_bar, 232'000'000), 0.75);
}

TEST_F(ComposeTest, PositionsAdvanceAtDisplayRatesWithoutNewSnapshots) {
  Compute(testing::Playing, Size{480, 270});
  const std::int64_t base = snapshot_->seek_bar.playhead.anchor_us;
  std::int64_t previous = ExtrapolatedPosition(snapshot_->seek_bar, base);
  double previous_fraction = PlayheadFraction(snapshot_->seek_bar, previous);
  const std::int64_t frame_us = 1'000'000 / 144;
  for (int frame = 1; frame <= 144; ++frame) {
    const std::int64_t position =
        ExtrapolatedPosition(snapshot_->seek_bar, base + (frame * frame_us));
    EXPECT_GT(position, previous);
    const double fraction = PlayheadFraction(snapshot_->seek_bar, position);
    EXPECT_GT(fraction, previous_fraction);
    previous = position;
    previous_fraction = fraction;
  }
}

TEST_F(ComposeTest, APausedPlayheadStaysPutAcrossDisplayFrames) {
  Compute(testing::Paused, Size{480, 270});
  const std::int64_t base = snapshot_->seek_bar.playhead.anchor_us;
  const std::int64_t position = ExtrapolatedPosition(snapshot_->seek_bar, base);
  const double fraction = PlayheadFraction(snapshot_->seek_bar, position);
  const std::int64_t frame_us = 1'000'000 / 144;
  for (int frame = 1; frame <= 144; ++frame) {
    const std::int64_t time = base + (frame * frame_us);
    const std::int64_t current =
        ExtrapolatedPosition(snapshot_->seek_bar, time);
    EXPECT_EQ(current, position);
    EXPECT_DOUBLE_EQ(PlayheadFraction(snapshot_->seek_bar, current), fraction);
  }
}

TEST_F(ComposeTest, TheErrorPanelAndSpinnerComeFromTheModes) {
  const DrawList error = Run(testing::Failed, 1.0F);
  EXPECT_NE(error.Describe().find("icon"), std::string::npos);
  const auto* scrim =
      std::get_if<RoundedRectCommand>(&error.Commands().front());
  ASSERT_NE(scrim, nullptr);
  EXPECT_EQ(scrim->rect, (Rect{0, 0, 480, 270}));
  const DrawList spinner = Run(testing::Buffering, 1.0F, 100'000);
  std::size_t dots = 0;
  for (const DrawCommand& command : spinner.Commands()) {
    if (const auto* box = std::get_if<RoundedRectCommand>(&command)) {
      if (box->rect.width == box->rect.height && box->rect.width < 20) {
        ++dots;
      }
    }
  }
  EXPECT_GE(dots, 8U);
}

class ErrorDetailsMotionTest : public ComposeTest {
 protected:
  Layout Closed(Size size, std::string menu,
                umbra::ui::Layout layout = umbra::ui::Layout::kDesktop) {
    settings_menu_ = std::move(menu);
    configure_ = [layout](umbra::ui::UiConfig& config) {
      config.layout = layout;
      config.error_details = true;
    };
    return Compute(
        [](umbra::ui::Harness& harness) {
          testing::Start(harness);
          harness.Send(umbra::ui::PlaybackFailed{
              .code = umbra::base::ErrorCode::kNetworkServerError,
              .facts = {.server_reply = 503, .server = {}, .codec = {}}});
        },
        size);
  }

  Layout Open(Size size) {
    harness_->Send(umbra::ui::Intent{umbra::ui::ToggleErrorDetails{}});
    snapshot_ = harness_->Snapshot();
    return Relayout(size);
  }
};

TEST_F(ErrorDetailsMotionTest,
       SummaryAndRowsMoveTogetherForPanelDrawerAndList) {
  const Size size{960, 540};
  for (const std::string menu : {"panel", "drawer", "list"}) {
    SCOPED_TRACE(menu);
    const Layout closed = Closed(size, menu);
    const Layout open = Open(size);
    ASSERT_TRUE(closed.error && closed.error->details);
    ASSERT_TRUE(open.error && open.error->details && open.error->details->open);
    ErrorDetailsMotion motion;
    motion.Follow({}, closed.error, size, 0, false);
    motion.Follow(closed.error, open.error, size, 0, false);
    const ErrorDetailsPose begin = motion.At(*open.error, 0);
    EXPECT_EQ(begin.rows, menu == "list" ? Point(24, 0) : Point(0, -8));
    EXPECT_FLOAT_EQ(begin.rows_alpha, 0);
    EXPECT_NE(begin.summary.title, Point{});
    if (menu == "list") {
      EXPECT_GT(begin.summary.title.x, 0);
    }
    EXPECT_GT(motion.At(*open.error, 100'000).rows_alpha, 0);
    EXPECT_TRUE(motion.Active(199'999));
    EXPECT_FALSE(motion.Active(200'000));
    EXPECT_EQ(motion.At(*open.error, 200'000).summary.title, Point{});

    motion.Follow(open.error, closed.error, size, 220'000, false);
    const ErrorDetailsPose closing = motion.At(*closed.error, 220'000);
    EXPECT_FLOAT_EQ(closing.summary.title.x, -begin.summary.title.x);
    EXPECT_FLOAT_EQ(closing.summary.title.y, -begin.summary.title.y);
    EXPECT_FLOAT_EQ(closing.rows_alpha, 1);
    motion.Follow(closed.error, closed.error, size, 300'000, true);
    EXPECT_FALSE(motion.Active(300'000));
    EXPECT_EQ(motion.At(*closed.error, 300'000).summary.title, Point{});
  }
}

TEST_F(ErrorDetailsMotionTest, DetailsFollowTheExplicitErrorStyle) {
  restyle_ = [](Style& style, const umbra::theme::Selection&) {
    style.error_style = "list";
  };
  const Size size{960, 540};
  const Layout closed = Closed(size, "sheet");
  const Layout open = Open(size);
  ASSERT_TRUE(closed.error && closed.error->details);
  ASSERT_TRUE(open.error && open.error->details && open.error->details->open);
  EXPECT_EQ(open.error->style, CardStyle::kList);

  ErrorDetailsMotion motion;
  motion.Follow({}, closed.error, size, 0, false);
  motion.Follow(closed.error, open.error, size, 0, false);
  EXPECT_EQ(motion.At(*open.error, 0).rows, Point(24, 0));
}

TEST_F(ErrorDetailsMotionTest,
       SheetClipsItsContentsAndReversesFromItsCurrentHeight) {
  const Size size{960, 540};
  const Layout closed = Closed(size, "sheet");
  const Layout open = Open(size);
  ASSERT_TRUE(closed.error && open.error);
  const float closed_height = closed.error->surface.height;
  const float open_height = open.error->surface.height;
  ASSERT_GT(open_height, closed_height);
  ErrorDetailsMotion motion;
  motion.Follow({}, closed.error, size, 0, false);
  motion.Follow(closed.error, open.error, size, 0, false);
  const ErrorDetailsPose first = motion.At(*open.error, 0);
  ASSERT_TRUE(first.sheet);
  EXPECT_FLOAT_EQ(first.sheet->height, closed_height);
  const ErrorDetailsPose middle = motion.At(*open.error, 80'000);
  ASSERT_TRUE(middle.sheet);
  EXPECT_GT(middle.sheet->height, closed_height);
  EXPECT_LT(middle.sheet->height, open_height);
  FrameInput input;
  input.view_model = snapshot_.get();
  input.layout = &open;
  input.style = &style_;
  input.shaper = &Shaper();
  input.catalogue = &catalogue_;
  input.viewport = size;
  input.error_details_pose = middle;
  const DrawList list = Compose(input);
  EXPECT_TRUE(
      std::ranges::any_of(list.Commands(), [&](const DrawCommand& command) {
        const auto* clip = std::get_if<PushClipCommand>(&command);
        return clip != nullptr && clip->rect == *middle.sheet;
      }));

  motion.Follow(open.error, closed.error, size, 80'000, false);
  const ErrorDetailsPose reversed = motion.At(*closed.error, 80'000);
  ASSERT_TRUE(reversed.sheet);
  EXPECT_FLOAT_EQ(reversed.sheet->height, middle.sheet->height);
  EXPECT_FALSE(motion.At(*closed.error, 280'000).sheet);
}

TEST_F(ErrorDetailsMotionTest,
       CompactDetailsEnterAsAPageAndReturnToTheSummary) {
  const Size size{400, 225};
  const Layout closed = Closed(size, "list");
  const Layout open = Open(size);
  ASSERT_TRUE(closed.error && open.error && open.error->details);
  ASSERT_TRUE(open.error->details->heading);
  ErrorDetailsMotion motion;
  motion.Follow({}, closed.error, size, 0, false);
  motion.Follow(closed.error, open.error, size, 0, false);
  const ErrorDetailsPose first = motion.At(*open.error, 0);
  EXPECT_EQ(first.body, Point(28, 0));
  EXPECT_FLOAT_EQ(first.body_alpha, 0);
  EXPECT_EQ(first.rows, Point(24, 0));
  const ErrorDetailsPose arrived = motion.At(*open.error, 190'000);
  EXPECT_EQ(arrived.body, Point{});
  EXPECT_FLOAT_EQ(arrived.body_alpha, 1);
  EXPECT_TRUE(motion.Active(190'000));
  motion.Follow(open.error, closed.error, size, 200'000, false);
  EXPECT_NE(motion.At(*closed.error, 200'000).summary.code, Point{});
  motion.Follow(closed.error, open.error, size, 400'000, true);
  EXPECT_FALSE(motion.Active(400'000));
  EXPECT_FLOAT_EQ(motion.At(*open.error, 400'000).body_alpha, 1);
}

TEST_F(ErrorDetailsMotionTest, TelevisionFillsAndScalesTheFocusedErrorPill) {
  const Size size{960, 540};
  Layout layout = Closed(size, "list", umbra::ui::Layout::kTv);
  ASSERT_TRUE(layout.error);
  const auto& buttons = layout.error->buttons;
  ASSERT_GE(buttons.size(), 2U);
  ASSERT_EQ(buttons[1].action, ErrorAction::kRetry);
  ASSERT_EQ(buttons[0].action, ErrorAction::kDetails);
  FrameInput input;
  input.view_model = snapshot_.get();
  input.layout = &layout;
  input.style = &style_;
  input.shaper = &Shaper();
  input.catalogue = &catalogue_;
  input.viewport = size;
  const Rgba white{1, 1, 1, 1};
  const Rgba quiet_white{1, 1, 1, 0.26F};
  const Rgba dark{12 / 255.0F, 16 / 255.0F, 32 / 255.0F, 1};
  const auto check = [&](const DrawList& list, const ErrorButton& button) {
    bool filled = false;
    bool scaled = false;
    bool dark_ink = false;
    for (const DrawCommand& command : list.Commands()) {
      if (const auto* box = std::get_if<RoundedRectCommand>(&command)) {
        filled |= box->rect == button.hit && box->fill == white;
        EXPECT_EQ(box->border_width, 0);
      } else if (const auto* move = std::get_if<PushMotionCommand>(&command)) {
        if (move->transform.a == 1.07F && move->transform.d == 1.07F) {
          scaled = true;
          const Point centre = move->transform.Apply(button.hit.Centre());
          EXPECT_NEAR(centre.x, button.hit.Centre().x, 0.001F);
          EXPECT_NEAR(centre.y, button.hit.Centre().y, 0.001F);
        }
      } else if (const auto* glyph = std::get_if<GlyphCommand>(&command)) {
        dark_ink |= glyph->color == dark;
      }
    }
    EXPECT_TRUE(filled);
    EXPECT_TRUE(scaled);
    EXPECT_TRUE(dark_ink);
  };
  layout.error->focus = ErrorAction::kRetry;
  check(Compose(input), buttons[1]);
  layout.error->focus = ErrorAction::kDetails;
  const DrawList details_focused = Compose(input);
  check(details_focused, buttons[0]);
  EXPECT_TRUE(std::ranges::any_of(
      details_focused.Commands(), [&](const DrawCommand& command) {
        const auto* box = std::get_if<RoundedRectCommand>(&command);
        return box != nullptr && box->rect == buttons[1].hit &&
               box->fill == quiet_white;
      }));
}

TEST_F(ComposeTest, TheFocusedControlGetsARingInTheFocusToken) {
  configure_ = [](umbra::ui::UiConfig& config) { config.focus_ring = true; };
  const DrawList list = Run(testing::Focused, 1.0F);
  const Rgba ring = style_.focus_ring;
  int rings = 0;
  for (const DrawCommand& command : list.Commands()) {
    if (const auto* box = std::get_if<RoundedRectCommand>(&command)) {
      if (box->border_width > 0 && box->fill.alpha == 0 &&
          box->border == ring) {
        ++rings;
      }
    }
  }
  EXPECT_EQ(rings, 1);
}

umbra::ui::TrackCatalogue MenuTracks() {
  umbra::ui::TrackCatalogue tracks;
  tracks.audio = {
      {.id = "a-en", .label = "English", .language = "en", .selected = true},
      {.id = "a-es", .label = "", .language = "es", .selected = false}};
  tracks.quality = {
      {.id = "v0", .label = "", .height = 360, .bitrate_bps = 800'000},
      {.id = "v1", .label = "", .height = 720, .bitrate_bps = 2'500'000},
      {.id = "v2", .label = "", .height = 1080, .bitrate_bps = 4'000'000}};
  return tracks;
}

void MenuOpen(umbra::ui::Harness& harness) {
  testing::Playing(harness);
  harness.Send(
      umbra::ui::SetMenu{.root = umbra::ui::BuildPlayerMenu(MenuTracks(), "")});
  harness.Send(umbra::ui::Activate{.id = umbra::ui::ControlId::kSettings});
}

void MenuInQuality(umbra::ui::Harness& harness) {
  MenuOpen(harness);
  harness.Send(umbra::ui::MenuPick{.index = 1});
}

TEST_F(LayoutTest, TheTwoRowLayoutMatchesTheBuiltInArrangement) {
  const Layout themed = Compute(testing::Playing, Size{480, 270});
  ASSERT_NE(theme_layout_, nullptr);
  EXPECT_EQ(theme_layout_->name, "two_row");
  theme_layout_ = nullptr;
  const Layout built_in = Compute(testing::Playing, Size{480, 270});
  EXPECT_EQ(themed.band, built_in.band);
  EXPECT_EQ(themed.time_box, built_in.time_box);
  EXPECT_EQ(themed.surfaces, built_in.surfaces);
  ASSERT_EQ(themed.controls.size(), built_in.controls.size());
  for (const ControlLayout& control : themed.controls) {
    const ControlLayout* other = built_in.Find(control.id);
    ASSERT_NE(other, nullptr);
    EXPECT_EQ(control.hit, other->hit);
  }
}

void WithSettings(umbra::ui::Harness& harness) {
  testing::Playing(harness);
  harness.Send(
      umbra::ui::SetMenu{.root = umbra::ui::BuildPlayerMenu(MenuTracks(), "")});
}

TEST_F(LayoutTest, TheTelevisionLayoutStacksProgressOverOneRowOfButtons) {
  theme_layout_ = testing::ExampleLayout("slate", "two_row_tv");
  const Layout layout = Compute(WithSettings, Size{960, 540});
  const ControlLayout* seek = layout.Find(umbra::ui::ControlId::kSeekBar);
  const ControlLayout* play = layout.Find(umbra::ui::ControlId::kPlayPause);
  const ControlLayout* settings = layout.Find(umbra::ui::ControlId::kSettings);
  ASSERT_NE(seek, nullptr);
  ASSERT_NE(play, nullptr);
  ASSERT_NE(settings, nullptr);
  ASSERT_TRUE(layout.time_box.has_value());
  EXPECT_FLOAT_EQ(seek->hit.Bottom(), play->hit.y);
  EXPECT_FLOAT_EQ(play->hit.y, settings->hit.y);
  EXPECT_LT(play->hit.Right(), layout.time_box->x);
  EXPECT_LT(layout.time_box->Right(), settings->hit.x);
}

TEST_F(LayoutTest, TheInlineLayoutPutsEveryItemOnOneRow) {
  theme_layout_ = testing::ExampleLayout("thread", "inline");
  time_mode_ = umbra::ui::TimeMode::kSplitRemaining;
  const Layout layout = Compute(testing::Playing, Size{960, 540});
  const ControlLayout* seek = layout.Find(umbra::ui::ControlId::kSeekBar);
  const ControlLayout* play = layout.Find(umbra::ui::ControlId::kPlayPause);
  const ControlLayout* fullscreen =
      layout.Find(umbra::ui::ControlId::kFullscreen);
  ASSERT_NE(seek, nullptr);
  ASSERT_NE(play, nullptr);
  ASSERT_NE(fullscreen, nullptr);
  ASSERT_TRUE(layout.time_box.has_value());
  ASSERT_TRUE(layout.secondary_time_box.has_value());
  EXPECT_FALSE(layout.combined_time);
  for (const ControlLayout& control : layout.controls) {
    EXPECT_FLOAT_EQ(control.hit.y, play->hit.y);
  }
  EXPECT_LT(play->hit.Right(), layout.time_box->x);
  EXPECT_LT(layout.time_box->Right(), seek->hit.x);
  EXPECT_LT(seek->hit.Right(), layout.secondary_time_box->x);
  EXPECT_LT(layout.secondary_time_box->Right(), fullscreen->hit.x);
}

TEST_F(LayoutTest, TheEdgeLayoutRunsProgressAlongTheBottomEdge) {
  theme_layout_ = testing::ExampleLayout("harbour", "edge");
  time_mode_ = umbra::ui::TimeMode::kRemaining;
  const Layout layout = Compute(testing::Playing, Size{960, 540});
  const ControlLayout* seek = layout.Find(umbra::ui::ControlId::kSeekBar);
  const ControlLayout* play = layout.Find(umbra::ui::ControlId::kPlayPause);
  ASSERT_NE(seek, nullptr);
  ASSERT_NE(play, nullptr);
  EXPECT_FLOAT_EQ(seek->hit.x, 0.0F);
  EXPECT_FLOAT_EQ(seek->hit.width, 960.0F);
  EXPECT_FLOAT_EQ(seek->track.Bottom(), 540.0F);
  EXPECT_LE(play->hit.Bottom(), seek->hit.y);
  EXPECT_TRUE(layout.combined_time);
  ASSERT_TRUE(layout.time_box.has_value());
  EXPECT_FALSE(layout.secondary_time_box.has_value());
}

TEST_F(LayoutTest, TheHybridLayoutSpreadsControlsOverFourRegions) {
  theme_layout_ = testing::ExampleLayout("harbour", "hybrid");
  const Layout layout = Compute(WithSettings, Size{480, 270});
  const ControlLayout* seek = layout.Find(umbra::ui::ControlId::kSeekBar);
  const ControlLayout* play = layout.Find(umbra::ui::ControlId::kPlayPause);
  const ControlLayout* settings = layout.Find(umbra::ui::ControlId::kSettings);
  const ControlLayout* mute = layout.Find(umbra::ui::ControlId::kMute);
  ASSERT_NE(seek, nullptr);
  ASSERT_NE(play, nullptr);
  ASSERT_NE(settings, nullptr);
  ASSERT_NE(mute, nullptr);
  EXPECT_NEAR(play->hit.Centre().x, 240.0F, 0.5F);
  EXPECT_NEAR(play->hit.Centre().y, 135.0F, 0.5F);
  EXPECT_LT(settings->hit.Bottom(), play->hit.y);
  EXPECT_GT(settings->hit.x, 240.0F);
  EXPECT_GT(mute->hit.y, play->hit.Bottom());
  EXPECT_LE(mute->hit.Bottom(), seek->hit.y);
}

TEST_F(LayoutTest, AShortWindowMovesTheCentreControlsIntoTheBottomRow) {
  theme_layout_ = testing::ExampleLayout("harbour", "hybrid");
  const Layout layout = Compute(WithSettings, Size{480, 200});
  const ControlLayout* play = layout.Find(umbra::ui::ControlId::kPlayPause);
  const ControlLayout* mute = layout.Find(umbra::ui::ControlId::kMute);
  const ControlLayout* settings = layout.Find(umbra::ui::ControlId::kSettings);
  ASSERT_NE(play, nullptr);
  ASSERT_NE(mute, nullptr);
  ASSERT_NE(settings, nullptr);
  EXPECT_FLOAT_EQ(play->hit.y, mute->hit.y);
  EXPECT_FLOAT_EQ(play->hit.x, style_.medium);
  EXPECT_LT(settings->hit.Bottom(), play->hit.y);
  EXPECT_TRUE(layout.InBand(play->hit.Centre()));
  for (const ControlLayout& left : layout.controls) {
    for (const ControlLayout& right : layout.controls) {
      if (left.id != right.id) {
        EXPECT_TRUE(left.hit.Intersected(right.hit).Empty());
      }
    }
  }
}

TEST_F(LayoutTest, ATallWindowKeepsTheCentreControlsMidPicture) {
  theme_layout_ = testing::ExampleLayout("harbour", "hybrid");
  const Layout layout = Compute(WithSettings, Size{480, 270});
  const ControlLayout* play = layout.Find(umbra::ui::ControlId::kPlayPause);
  const ControlLayout* mute = layout.Find(umbra::ui::ControlId::kMute);
  ASSERT_NE(play, nullptr);
  ASSERT_NE(mute, nullptr);
  EXPECT_NEAR(play->hit.Centre().y, 135.0F, 1.0F);
  EXPECT_LT(play->hit.Bottom(), mute->hit.y);
}

void SkippableAdInPod(umbra::ui::Harness& harness) {
  harness.Prepare(true);
  harness.Send(umbra::ui::AdBreakStarted{.owner = umbra::ui::AdInputOwner::kUi,
                                         .skippable = true,
                                         .countdown_seconds = 7,
                                         .pod_index = 1,
                                         .pod_size = 3});
}

TEST_F(LayoutTest, TheAdStatusTextSitsAboveTheControlsInEveryLayout) {
  for (const auto& layout_under_test :
       {testing::DefaultTheme().layout,
        testing::ExampleLayout("thread", "inline"),
        testing::ExampleLayout("harbour", "edge")}) {
    theme_layout_ = layout_under_test;
    const Layout layout = Compute(SkippableAdInPod, Size{960, 540});
    SCOPED_TRACE(theme_layout_->name);
    ASSERT_TRUE(layout.ad_position.has_value());
    ASSERT_TRUE(layout.ad_countdown.has_value());
    ASSERT_FALSE(layout.controls.empty());
    for (const ControlLayout& control : layout.controls) {
      EXPECT_LE(layout.ad_position->origin.y, control.hit.y);
      EXPECT_LE(layout.ad_countdown->origin.y, control.hit.y);
      EXPECT_FALSE(layout.IntersectsProviderReserved(control.hit));
    }
  }
}

TEST(AdBarTest, TheAdEndsJustAboveTheMeasuredBar) {
  const umbra::ui::ControlSpacing spacing{.gap_px = 16,
                                          .button_gap_px = 20,
                                          .row_gap_px = 12,
                                          .side_px = 20,
                                          .bottom_px = 14};
  struct Case {
    Size viewport;
    bool touch = false;
    bool tv = false;
    std::size_t rows = 1;
    bool edge = false;
    bool glass = false;
    float band = 0;
  };
  for (const Case& item :
       {Case{.viewport = {960, 540}, .rows = 2, .band = 65},
        Case{.viewport = {960, 540}, .band = 53},
        Case{.viewport = {960, 540}, .rows = 2, .edge = true, .band = 53},
        Case{.viewport = {960, 540}, .glass = true, .band = 65},
        Case{.viewport = {960, 540}, .rows = 2, .glass = true, .band = 81},
        Case{.viewport = {960, 540}, .touch = true, .rows = 2, .band = 88},
        Case{.viewport = {960, 540},
             .touch = true,
             .rows = 2,
             .edge = true,
             .band = 102},
        Case{.viewport = {400, 225}, .rows = 2, .band = 59},
        Case{.viewport = {400, 225}, .band = 54},
        Case{.viewport = {400, 225}, .glass = true, .band = 60},
        Case{.viewport = {330, 587}, .rows = 2, .band = 70},
        Case{.viewport = {1440, 810}, .tv = true, .rows = 2, .band = 97.5F},
        Case{.viewport = {200, 113}, .rows = 2, .glass = true, .band = 47},
        Case{.viewport = {200, 113}, .touch = true, .band = 53}}) {
    SCOPED_TRACE(::testing::Message()
                 << item.viewport.width << " rows " << item.rows << " touch "
                 << item.touch << " edge " << item.edge << " glass "
                 << item.glass);
    float target = item.touch ? 48.0F : 44.0F;
    if (item.tv) {
      target = 72;
    }
    const BarConditions bar{.viewport = item.viewport,
                            .target = target,
                            .touch = item.touch,
                            .tv = item.tv,
                            .edge = item.edge,
                            .glass = item.glass
                                         ? umbra::ui::ControlGlass::kInset
                                         : umbra::ui::ControlGlass::kFull};
    const AdBarSizes sizes =
        AdBarSizesFor(BarSpacingFor(spacing, bar),
                      AdBarConditions{.viewport = bar.viewport,
                                      .target = bar.target,
                                      .track = item.tv ? 6.0F : 4.0F,
                                      .rows = item.rows,
                                      .touch = bar.touch,
                                      .tv = bar.tv,
                                      .edge = bar.edge,
                                      .glass = item.glass,
                                      .pills = true});
    EXPECT_FLOAT_EQ(sizes.band, item.band);
    EXPECT_GE(sizes.band, sizes.above + sizes.row + sizes.below);
  }
}

TEST(AdBarTest, EachCaseDecidesWhetherTheVolumeShows) {
  EXPECT_TRUE(ShowsAdVolume({960, 540}, false, false));
  EXPECT_TRUE(ShowsAdVolume({960, 540}, true, false));
  EXPECT_TRUE(ShowsAdVolume({400, 225}, false, false));
  EXPECT_EQ(ShowsAdVolume({330, 587}, false, false), kUprightAdVolume);
  EXPECT_EQ(ShowsAdVolume({300, 169}, false, false), kNarrowAdVolume);
  EXPECT_EQ(ShowsAdVolume({400, 225}, true, false), kSmallTouchAdVolume);
}

void SkippableAdWithALink(umbra::ui::Harness& harness) {
  harness.Prepare(true);
  harness.Send(umbra::ui::AdBreakStarted{.owner = umbra::ui::AdInputOwner::kUi,
                                         .skippable = true,
                                         .countdown_seconds = 4,
                                         .pod_index = 1,
                                         .pod_size = 2,
                                         .click_through = true});
  harness.Send(umbra::ui::AdPlaybackStarted{});
  harness.Send(umbra::ui::AdProgressChanged{.position_us = 6'000'000,
                                            .duration_us = 15'000'000});
}

void ExpectAdPartsApart(const Layout& layout) {
  std::vector<Rect> parts{layout.ad_track->clock, layout.ad_track->track,
                          layout.ad_bar->badge.value_or(Rect{})};
  std::erase_if(parts, [](const Rect& part) { return part.Empty(); });
  for (const ControlLayout& control : layout.controls) {
    parts.push_back(control.pill.has_value() ? control.pill->box
                                             : control.icon);
  }
  for (std::size_t first = 0; first < parts.size(); ++first) {
    EXPECT_FALSE(layout.IntersectsProviderReserved(parts[first]));
    EXPECT_GE(parts[first].x, 0);
    EXPECT_LE(parts[first].Right(), layout.viewport.width);
    for (std::size_t second = first + 1; second < parts.size(); ++second) {
      EXPECT_TRUE(parts[first].Intersected(parts[second]).Empty())
          << first << " and " << second;
    }
  }
}

TEST_F(LayoutTest, TheAdBarKeepsItsPartsApartAndOffTheAd) {
  configure_ = [](umbra::ui::UiConfig& config) {
    config.control_spacing = umbra::ui::ControlSpacing{.gap_px = 16,
                                                       .button_gap_px = 20,
                                                       .row_gap_px = 12,
                                                       .side_px = 20,
                                                       .bottom_px = 14};
  };
  for (const auto& layout_under_test :
       {testing::DefaultTheme().layout,
        testing::ExampleLayout("thread", "inline"),
        testing::ExampleLayout("harbour", "edge")}) {
    theme_layout_ = layout_under_test;
    for (const Locale locale : {Locale::kEnglish, Locale::kPseudoMirrored}) {
      for (const Size viewport :
           {Size{960, 540}, Size{560, 315}, Size{400, 225}, Size{330, 587},
            Size{300, 169}, Size{241, 136}}) {
        SCOPED_TRACE(::testing::Message()
                     << theme_layout_->name << " " << viewport.width);
        const Layout layout =
            Compute(SkippableAdWithALink, viewport, {}, locale);
        ASSERT_TRUE(layout.ad_bar.has_value());
        ASSERT_TRUE(layout.ad_track.has_value());
        ExpectAdTargetsOutsideProvider(layout, 24);
        const ControlLayout* const skip =
            layout.Find(umbra::ui::ControlId::kSkipAd);
        ASSERT_NE(skip, nullptr);
        ASSERT_TRUE(skip->pill.has_value());
        EXPECT_FALSE(skip->pill->solid);
        EXPECT_FALSE(skip->label->text.empty());
        ExpectAdPartsApart(layout);
      }
    }
  }
}

TEST_F(LayoutTest, TheVolumeSliderOpensInsideTheAdBar) {
  restyle_ = UseBaseTokenMetrics;
  theme_layout_ = testing::ExampleLayout("thread", "inline");
  configure_ = [](umbra::ui::UiConfig& config) {
    config.control_spacing = umbra::ui::ControlSpacing{.gap_px = 16,
                                                       .button_gap_px = 20,
                                                       .row_gap_px = 12,
                                                       .side_px = 20,
                                                       .bottom_px = 14};
  };
  const Layout closed = Compute(SkippableAdWithALink, Size{960, 540});
  EXPECT_TRUE(closed.volume_available);
  EXPECT_EQ(closed.Find(umbra::ui::ControlId::kVolume), nullptr);
  volume_open_ = true;
  const Layout open = Relayout(Size{960, 540});
  const ControlLayout* const volume = open.Find(umbra::ui::ControlId::kVolume);
  const ControlLayout* const mute = open.Find(umbra::ui::ControlId::kMute);
  ASSERT_NE(volume, nullptr);
  ASSERT_NE(mute, nullptr);
  EXPECT_FALSE(volume->vertical);
  EXPECT_FLOAT_EQ(volume->track.x, mute->icon.Right() + 13);
  EXPECT_FLOAT_EQ(volume->track.width, 84);
  EXPECT_FLOAT_EQ(volume->track.Centre().y, mute->icon.Centre().y);
  for (const umbra::ui::ControlId id :
       {umbra::ui::ControlId::kAdLearnMore, umbra::ui::ControlId::kSkipAd,
        umbra::ui::ControlId::kFullscreen}) {
    ASSERT_NE(closed.Find(id), nullptr);
    ASSERT_NE(open.Find(id), nullptr);
    EXPECT_EQ(open.Find(id)->hit, closed.Find(id)->hit);
  }
  ExpectAdTargetsOutsideProvider(closed, 24);
  EXPECT_FALSE(open.IntersectsProviderReserved(volume->hit));
  EXPECT_EQ(open.HitTest(volume->track.Centre()), volume->id);
}

umbra::ui::ControlSpacing AdSpacing() {
  return umbra::ui::ControlSpacing{.gap_px = 16,
                                   .button_gap_px = 20,
                                   .row_gap_px = 12,
                                   .side_px = 20,
                                   .bottom_px = 14};
}

void MutedAdWithoutRoom(umbra::ui::Harness& harness) {
  harness.Prepare(true);
  harness.Send(umbra::ui::ReportAdVolume{.fits = false});
  SkippableAdWithALink(harness);
  harness.Send(umbra::ui::VolumeChanged{.volume = 1, .muted = true});
}

class AdSoundTest : public LayoutTest {
 protected:
  void SetUp() override {
    LayoutTest::SetUp();
    configure_ = [](umbra::ui::UiConfig& config) {
      config.control_spacing = AdSpacing();
    };
  }

  void TurnOn() {
    harness_->Send(umbra::ui::VolumeChanged{.volume = 1, .muted = false});
    snapshot_ = harness_->Snapshot();
  }

  Layout Frame(AdBarMotion& motion, const Layout& last, Size viewport,
               std::int64_t now_us, bool reduced = false) {
    motion.Follow(*snapshot_, last, viewport, now_us);
    ad_speaker_ = motion.HoldsSpeaker();
    ad_steps_ = motion.HeldSteps();
    Layout layout = Relayout(viewport);
    motion.Settle(layout, now_us, reduced);
    return layout;
  }
};

TEST_F(AdSoundTest, TheSpeakerLeadsTheAdButtonsAndLeavesThemInPlace) {
  using umbra::ui::ControlId;
  struct Case {
    Size viewport;
    bool touch = false;
    float gap = 0;
    Size target;
  };
  for (const Case& item :
       {Case{.viewport = {330, 587},
             .touch = true,
             .gap = 10,
             .target = {46, 48}},
        Case{.viewport = {330, 587}, .gap = 10, .target = {34, 44}},
        Case{.viewport = {400, 225},
             .touch = true,
             .gap = 14,
             .target = {46, 48}},
        Case{.viewport = {300, 169}, .gap = 10, .target = {34, 44}},
        Case{.viewport = {200, 113},
             .touch = true,
             .gap = 8,
             .target = {39, 48}},
        Case{.viewport = {200, 113}, .gap = 8, .target = {32, 44}}}) {
    SCOPED_TRACE(::testing::Message()
                 << item.viewport.width << (item.touch ? " touch" : " mouse"));
    for (const auto& layout_under_test :
         {testing::DefaultTheme().layout,
          testing::ExampleLayout("thread", "inline"),
          testing::ExampleLayout("harbour", "edge")}) {
      theme_layout_ = layout_under_test;
      volume_touch_ = item.touch;
      const Layout muted = Compute(MutedAdWithoutRoom, item.viewport);
      const ControlLayout* const speaker = muted.Find(ControlId::kMute);
      const ControlLayout* const more = muted.Find(ControlId::kAdLearnMore);
      const ControlLayout* const skip = muted.Find(ControlId::kSkipAd);
      ASSERT_NE(speaker, nullptr);
      ASSERT_NE(skip, nullptr);
      EXPECT_EQ(more != nullptr, item.viewport.width >= 240);
      const ControlLayout* const next = more == nullptr ? skip : more;
      ASSERT_TRUE(next != nullptr && next->pill.has_value());
      EXPECT_NEAR(next->pill->box.x - speaker->icon.Centre().x - 12, item.gap,
                  0.01F);
      EXPECT_NEAR(speaker->hit.width, item.target.width, 0.01F);
      EXPECT_NEAR(speaker->hit.height, item.target.height, 0.01F);
      EXPECT_FALSE(muted.IntersectsProviderReserved(speaker->hit));
      EXPECT_EQ(muted.HitTest(speaker->hit.Centre()), ControlId::kMute);
      ExpectAdPartsApart(muted);
      TurnOn();
      const Layout loud = Relayout(item.viewport);
      EXPECT_EQ(loud.Find(ControlId::kMute), nullptr);
      EXPECT_EQ(loud.band, muted.band);
      for (const ControlId id :
           {ControlId::kAdLearnMore, ControlId::kSkipAd, ControlId::kPlayPause,
            ControlId::kFullscreen}) {
        const ControlLayout* const before = muted.Find(id);
        const ControlLayout* const after = loud.Find(id);
        ASSERT_EQ(before == nullptr, after == nullptr);
        if (before != nullptr) {
          EXPECT_EQ(before->hit, after->hit);
        }
      }
    }
  }
}

TEST_F(AdSoundTest, TheLineGrowsIntoTheSpeakersPlace) {
  constexpr Size kViewport{300, 169};
  theme_layout_ = testing::ExampleLayout("thread", "inline");
  const Layout muted = Compute(MutedAdWithoutRoom, kViewport);
  AdBarMotion motion;
  Frame(motion, muted, kViewport, 0);
  EXPECT_FALSE(motion.Active(0));
  TurnOn();
  const Layout fading = Frame(motion, muted, kViewport, 1'000'000);
  ASSERT_TRUE(fading.ad_bar->speaker.has_value());
  EXPECT_EQ(fading.ad_track->track, muted.ad_track->track);
  EXPECT_FLOAT_EQ(fading.ad_bar->speaker_room, 34);
  EXPECT_NEAR(motion.PoseAt(1'780'000, false).speaker->line, 0, 0.001F);
  EXPECT_FLOAT_EQ(motion.PoseAt(2'120'000, false).speaker->line, 1);
  harness_->Send(umbra::ui::AdProgressChanged{.position_us = 7'000'000,
                                              .duration_us = 15'000'000});
  snapshot_ = harness_->Snapshot();
  Frame(motion, fading, kViewport, 1'500'000);
  EXPECT_FLOAT_EQ(motion.PoseAt(1'790'000, false).speaker->icon,
                  AdSoundPoseAt(790, false).icon);
  const Layout grown = Frame(motion, fading, kViewport, 2'120'000);
  EXPECT_FALSE(motion.Active(2'120'000));
  EXPECT_FALSE(grown.ad_bar->speaker.has_value());
  EXPECT_NEAR(grown.ad_track->track.width, muted.ad_track->track.width + 34,
              0.01F);
}

TEST_F(AdSoundTest, ALineThatGaveWayAndTheLabelComeBackTogether) {
  constexpr Size kViewport{330, 587};
  theme_layout_ = testing::DefaultTheme().layout;
  const Layout muted = Compute(MutedAdWithoutRoom, kViewport);
  ASSERT_TRUE(muted.ad_bar->labels.has_value());
  ASSERT_TRUE(muted.ad_bar->labels->shortened);
  AdBarMotion motion;
  Frame(motion, muted, kViewport, 0);
  TurnOn();
  const Layout fading = Frame(motion, muted, kViewport, 1'000'000);
  EXPECT_TRUE(fading.ad_bar->labels->shortened);
  const Layout opened = Frame(motion, fading, kViewport, 1'880'000);
  EXPECT_FALSE(opened.ad_bar->labels->shortened);
  const AdBarPose pose = motion.PoseAt(1'880'000, false);
  ASSERT_TRUE(pose.opening.has_value());
  EXPECT_FLOAT_EQ(pose.opening->closed, AdOpeningPoseAt(60).closed);
  EXPECT_TRUE(motion.Active(2'159'000));
  EXPECT_FALSE(motion.Active(2'160'000));
}

TEST_F(AdSoundTest, ReducedMotionKeepsTheStepsWithoutMovement) {
  const AdSoundPose early = AdSoundPoseAt(30, true);
  EXPECT_FLOAT_EQ(early.cross, 0);
  EXPECT_NEAR(early.waves, 0, 0.001F);
  const AdSoundPose shown = AdSoundPoseAt(400, true);
  EXPECT_FLOAT_EQ(shown.waves, 1);
  EXPECT_FLOAT_EQ(shown.icon, 1);
  EXPECT_FLOAT_EQ(AdSoundPoseAt(700, true).icon, 0);
  EXPECT_NEAR(AdSoundPoseAt(779, true).line, 0, 0.001F);
  EXPECT_FLOAT_EQ(AdSoundPoseAt(780, true).line, 1);
}

TEST_F(AdSoundTest, GivesWayInOneOrder) {
  using umbra::ui::ControlId;
  theme_layout_ = testing::ExampleLayout("thread", "inline");
  int steps = 0;
  for (int pixels = 470; pixels >= 340; pixels -= 5) {
    SCOPED_TRACE(pixels);
    const auto width = static_cast<float>(pixels);
    volume_touch_ = true;
    const Layout layout = Compute(MutedAdWithoutRoom, Size{width, width / 2});
    EXPECT_GE(layout.ad_bar->steps, steps);
    steps = layout.ad_bar->steps;
    EXPECT_EQ(layout.ad_track->track.Empty(), steps >= 1);
    EXPECT_EQ(layout.ad_track->clock.width <= 0, steps >= 3);
    EXPECT_EQ(layout.ad_bar->labels.has_value(), steps < 4);
    for (const ControlId id :
         {ControlId::kPlayPause, ControlId::kMute, ControlId::kAdLearnMore,
          ControlId::kSkipAd, ControlId::kFullscreen}) {
      EXPECT_NE(layout.Find(id), nullptr);
    }
    ExpectAdPartsApart(layout);
  }
  EXPECT_GE(steps, 1);
}

TEST_F(AdSoundTest, AThemeWithOneSlotCountsItsAdButtons) {
  using umbra::ui::ControlId;
  auto one = std::make_shared<umbra::theme::ThemeLayout>();
  one->name = "one";
  one->classes = {"desktop"};
  one->rest = "all";
  one->slots = {{.name = "all", .controls = {"play_pause", "fullscreen"}}};
  one->regions = {
      {.name = "bottom",
       .surface = {},
       .rows = {{.items = {{.kind = umbra::theme::LayoutItemKind::kSlot,
                            .slot = "all"}}}}}};
  theme_layout_ = one;
  const Layout layout = Compute(MutedAdWithoutRoom, Size{300, 169});
  ASSERT_TRUE(layout.ad_bar.has_value());
  const ControlLayout* const skip = layout.Find(ControlId::kSkipAd);
  ASSERT_NE(skip, nullptr);
  EXPECT_GE(skip->pill->box.y - layout.band.y, 7.9F);
}

TEST(AdLabelTest, SplitsWhereTheTwoFormsDiffer) {
  const auto split = [](std::string_view full, std::string_view brief) {
    const std::optional<AdLabelParts> parts = SplitAdLabel(full, brief);
    return parts.has_value() ? parts->head + "|" + parts->word + "|" +
                                   parts->slash + "|" + parts->tail
                             : std::string();
  };
  EXPECT_EQ(split("Ad 1 of 2", "Ad 1/2"), "Ad 1| of |/|2");
  EXPECT_EQ(split("Anuncio 1 de 2", "Anuncio 1/2"), "Anuncio 1| de |/|2");
  EXPECT_EQ(split("Anunci 11 de 12", "Anunci 11/12"), "Anunci 11| de |/|12");
  EXPECT_EQ(split("Реклама 1 из 2", "Реклама 1/2"), "Реклама 1| из |/|2");
  EXPECT_EQ(split("Same", "Same"), "");
}

TEST_F(LayoutTest, AThemeWithoutSpacingKeepsTheAdBand) {
  const Layout layout = Compute(SkippableAdWithALink, Size{960, 540});
  EXPECT_FALSE(layout.ad_bar.has_value());
  EXPECT_TRUE(layout.ad_countdown.has_value());
}

TEST(DesktopThemeTest, TheDefaultThemeServesTheDesktopClass) {
  const absl::StatusOr<DesktopTheme> theme = OpenDesktopTheme(ThemeRequest{});
  ASSERT_TRUE(theme.ok()) << theme.status();
  EXPECT_EQ(theme->id, "cat.lux.theme.dawn");
  ASSERT_NE(theme->layout, nullptr);
  EXPECT_EQ(theme->layout->name, "two_rows");
  EXPECT_TRUE(theme->diagnostics.empty());
  EXPECT_FALSE(theme->fell_back);
}

TEST(DesktopThemeTest, AnUnknownThemeOrLayoutFallsBackAndSaysWhy) {
  const absl::StatusOr<DesktopTheme> theme = OpenDesktopTheme(
      ThemeRequest{.id = "absent", .options = {}, .layout = "two_row_tv"});
  ASSERT_TRUE(theme.ok()) << theme.status();
  EXPECT_EQ(theme->id, "cat.lux.theme.dawn");
  ASSERT_NE(theme->layout, nullptr);
  EXPECT_EQ(theme->layout->name, "two_rows");
  EXPECT_EQ(theme->diagnostics.size(), 2U);
  EXPECT_TRUE(theme->fell_back);
}

TEST(BarSpacingTest, FollowsThePlayerAndTheInput) {
  const umbra::ui::ControlSpacing comet{.gap_px = 22,
                                        .button_gap_px = 26,
                                        .row_gap_px = 12,
                                        .side_px = 36,
                                        .bottom_px = 24};
  struct Case {
    BarConditions conditions;
    std::array<float, 6> sizes{};
    std::optional<float> text;
  };
  const std::array<Case, 9> cases{{
      {.conditions = {.viewport = {960, 540}, .target = 44},
       .sizes = {24, 22, 26, 12, 36, 24},
       .text = {}},
      {.conditions = {.viewport = {620, 348}, .target = 44},
       .sizes = {24, 22, 26, 12, 36, 24},
       .text = {}},
      {.conditions = {.viewport = {619, 348}, .target = 44},
       .sizes = {24, 14, 16, 12, 18, 14},
       .text = 13},
      {.conditions = {.viewport = {479, 270}, .target = 44},
       .sizes = {24, 11, 14, 9, 12, 10},
       .text = 12},
      {.conditions = {.viewport = {360, 640}, .target = 44},
       .sizes = {24, 12, 16, 12, 16, 18},
       .text = {}},
      {.conditions =
           {.viewport = {960, 540}, .target = 48, .touch = true, .edge = true},
       .sizes = {24, 22, 26, 18, 36, 33},
       .text = {}},
      {.conditions = {.viewport = {384, 216}, .target = 48, .touch = true},
       .sizes = {24, 11, 20, 9, 12, 10},
       .text = 12},
      {.conditions =
           {.viewport = {384, 216}, .target = 48, .touch = true, .edge = true},
       .sizes = {24, 11, 20, 9, 12, 19},
       .text = 12},
      {.conditions = {.viewport = {1920, 1080}, .target = 72, .tv = true},
       .sizes = {36, 33, 39, 18, 54, 36},
       .text = {}},
  }};
  for (const Case& item : cases) {
    SCOPED_TRACE(::testing::Message() << item.conditions.viewport.width << "x"
                                      << item.conditions.viewport.height);
    const BarSpacing sizes = BarSpacingFor(comet, item.conditions);
    EXPECT_EQ((std::array<float, 6>{sizes.box, sizes.gap, sizes.button_gap,
                                    sizes.row_gap, sizes.side, sizes.bottom}),
              item.sizes);
    EXPECT_EQ(sizes.text, item.text);
  }
}

TEST(BarSpacingTest, AGlassPanelStandsOffTheEdges) {
  const umbra::ui::ControlSpacing spacing{.gap_px = 14,
                                          .button_gap_px = 18,
                                          .row_gap_px = 12,
                                          .side_px = 20,
                                          .bottom_px = 14};
  const auto place = [&spacing](Size viewport) {
    return BarSpacingFor(spacing, {.viewport = viewport,
                                   .target = 44,
                                   .glass = umbra::ui::ControlGlass::kInset});
  };
  const BarSpacing wide = place({960, 540});
  EXPECT_EQ(wide.glass_side, 20);
  EXPECT_EQ(wide.glass_bottom, 16);
  EXPECT_EQ(wide.glass_radius, 18);
  EXPECT_EQ(wide.side, 38);
  EXPECT_EQ(wide.bottom, 28);
  EXPECT_EQ(place({360, 640}).glass_side, 12);
  EXPECT_EQ(place({400, 225}).glass_radius, 14);
}

TEST(CaptionPlacementTest, FollowsTheThemeAndTheSizeOfThePlayer) {
  struct Case {
    std::int64_t captions_px = 0;
    CaptionConditions conditions;
    CaptionPlacement placement;
  };
  const auto cases = std::to_array<Case>({
      {.captions_px = 80,
       .conditions = {.viewport = {960, 540}, .rows = 2},
       .placement = {.shown = 80, .hidden = 24, .card = 80, .text = {}}},
      {.captions_px = 80,
       .conditions = {.viewport = {619, 348}, .rows = 2},
       .placement = {.shown = 80, .hidden = 24, .card = 80, .text = 15}},
      {.captions_px = 80,
       .conditions = {.viewport = {479, 270}, .rows = 2},
       .placement = {.shown = 58, .hidden = 12, .card = 58, .text = 13}},
      {.captions_px = 80,
       .conditions = {.viewport = {339, 191}, .rows = 2},
       .placement = {.shown = 58, .hidden = 12, .card = 58, .text = 12}},
      {.captions_px = 80,
       .conditions = {.viewport = {360, 640}, .rows = 2, .touch = true},
       .placement = {.shown = 80, .hidden = 24, .card = 80, .text = 15}},
      {.captions_px = 72,
       .conditions = {.viewport = {400, 225}, .rows = 1},
       .placement = {.shown = 48, .hidden = 12, .card = 48, .text = 13}},
      {.captions_px = 88,
       .conditions = {.viewport = {400, 225}, .rows = 1, .glass = true},
       .placement = {.shown = 58, .hidden = 12, .card = 58, .text = 13}},
      {.captions_px = 104,
       .conditions = {.viewport = {400, 225}, .rows = 2, .glass = true},
       .placement = {.shown = 74, .hidden = 12, .card = 74, .text = 13}},
      {.captions_px = 98,
       .conditions = {.viewport = {400, 225}, .rows = 3},
       .placement = {.shown = 72, .hidden = 12, .card = 72, .text = 13}},
      {.captions_px = 98,
       .conditions = {.viewport = {330, 186},
                      .rows = 3,
                      .live = LiveKind::kFixed},
       .placement = {.shown = 84, .hidden = 12, .card = 72, .text = 12}},
      {.captions_px = 66,
       .conditions =
           {.viewport = {400, 225}, .rows = 1, .touch = true, .edge = true},
       .placement = {.shown = 57, .hidden = 24, .card = 78, .text = 13}},
      {.captions_px = 104,
       .conditions = {.viewport = {600, 338}, .rows = 2, .glass = true},
       .placement = {.shown = 92, .hidden = 24, .card = 92, .text = 15}},
      {.captions_px = 80,
       .conditions = {.viewport = {960, 540},
                      .rows = 2,
                      .live = LiveKind::kFixed},
       .placement = {.shown = 62, .hidden = 24, .card = 62, .text = {}}},
      {.captions_px = 104,
       .conditions = {.viewport = {960, 540},
                      .rows = 2,
                      .glass = true,
                      .live = LiveKind::kFixed},
       .placement = {.shown = 84, .hidden = 24, .card = 84, .text = {}}},
      {.captions_px = 72,
       .conditions = {.viewport = {960, 540},
                      .rows = 1,
                      .live = LiveKind::kFixed},
       .placement = {.shown = 72, .hidden = 24, .card = 72, .text = {}}},
      {.captions_px = 72,
       .conditions = {.viewport = {360, 640},
                      .rows = 1,
                      .touch = true,
                      .live = LiveKind::kRewind},
       .placement = {.shown = 124, .hidden = 24, .card = 100, .text = 15}},
      {.captions_px = 88,
       .conditions = {.viewport = {360, 640},
                      .rows = 1,
                      .glass = true,
                      .live = LiveKind::kRewind},
       .placement = {.shown = 112, .hidden = 24, .card = 112, .text = 15}},
      {.captions_px = 72,
       .conditions = {.viewport = {600, 338},
                      .rows = 1,
                      .live = LiveKind::kRewind},
       .placement = {.shown = 82, .hidden = 24, .card = 82, .text = 15}},
      {.captions_px = 88,
       .conditions = {.viewport = {600, 338},
                      .rows = 1,
                      .glass = true,
                      .live = LiveKind::kRewind},
       .placement = {.shown = 96, .hidden = 24, .card = 96, .text = 15}},
      {.captions_px = 72,
       .conditions = {.viewport = {400, 225},
                      .rows = 1,
                      .live = LiveKind::kRewind},
       .placement = {.shown = 58, .hidden = 12, .card = 58, .text = 13}},
      {.captions_px = 66,
       .conditions =
           {.viewport = {960, 540}, .rows = 1, .touch = true, .edge = true},
       .placement = {.shown = 75, .hidden = 24, .card = 66, .text = {}}},
      {.captions_px = 80,
       .conditions = {.viewport = {1920, 1080}, .rows = 2, .tv = true},
       .placement = {.shown = 120, .hidden = 36, .card = 120, .text = {}}},
  });
  for (const Case& item : cases) {
    SCOPED_TRACE(::testing::Message() << item.conditions.viewport.width << "x"
                                      << item.conditions.viewport.height << " "
                                      << item.conditions.rows << " rows");
    EXPECT_EQ(CaptionPlacementFor(item.captions_px, item.conditions),
              item.placement);
  }
}

TEST(BarSpacingTest, NeighbouringTargetsMeetInTheMiddle) {
  const umbra::ui::ControlSpacing dawn{.gap_px = 16,
                                       .button_gap_px = 20,
                                       .row_gap_px = 12,
                                       .side_px = 20,
                                       .bottom_px = 14};
  const auto areas = [&dawn](const BarConditions& conditions) {
    const BarSpacing sizes = BarSpacingFor(dawn, conditions);
    return std::array<float, 6>{sizes.button_above, sizes.button_across,
                                sizes.button_below, sizes.row_reach,
                                sizes.seek_reach,   sizes.reach};
  };
  EXPECT_EQ(areas({.viewport = {960, 540}, .target = 44}),
            (std::array<float, 6>{10, 8, 10, 10, 6, 10}));
  EXPECT_EQ(areas({.viewport = {400, 225}, .target = 44}),
            (std::array<float, 6>{10, 7, 10, 10, 5, 10}));
  EXPECT_EQ(areas({.viewport = {960, 540}, .target = 48, .touch = true}),
            (std::array<float, 6>{10, 11, 14, 10, 9, 12}));
  EXPECT_EQ(areas({.viewport = {960, 540}, .target = 44, .touch = true}),
            (std::array<float, 6>{10, 11, 14, 10, 9, 10}));
  EXPECT_EQ(areas({.viewport = {400, 225}, .target = 48, .touch = true}),
            (std::array<float, 6>{10, 10, 10, 10, 5, 12}));
  EXPECT_EQ(areas({.viewport = {1920, 1080}, .target = 72, .tv = true}),
            (std::array<float, 6>{18, 15, 18, 9, 9, 18}));
}

TEST_F(LayoutTest, ThemedSpacingSharesTheSpaceBetweenTheTargets) {
  theme_layout_ = testing::ExampleLayout("thread", "inline");
  configure_ = [](umbra::ui::UiConfig& config) {
    config.control_spacing = umbra::ui::ControlSpacing{.gap_px = 16,
                                                       .button_gap_px = 20,
                                                       .row_gap_px = 12,
                                                       .side_px = 20,
                                                       .bottom_px = 14};
  };
  const Layout layout = Compute(testing::Playing, Size{960, 540});
  std::vector<const ControlLayout*> buttons;
  for (const ControlLayout& control : layout.controls) {
    if (control.region == "bottom" && !control.slider) {
      buttons.push_back(&control);
    }
  }
  ASSERT_GT(buttons.size(), 2U);
  for (const ControlLayout* button : buttons) {
    EXPECT_FLOAT_EQ(button->icon.Centre().y, 540 - 14 - 12);
    EXPECT_FLOAT_EQ(button->hit.width, 24 + 16);
    EXPECT_FLOAT_EQ(button->hit.height, 10 + 24 + 10);
    for (const ControlLayout* other : buttons) {
      if (other != button) {
        EXPECT_TRUE(button->hit.Intersected(other->hit).Empty());
      }
    }
  }
  const auto* const left = std::ranges::min(
      buttons, {}, [](const ControlLayout* control) { return control->hit.x; });
  EXPECT_FLOAT_EQ(left->icon.Centre().x, 20 + 12);
}

TEST_F(LayoutTest, TheSeekBarAreaFollowsTheTrackAndTheInput) {
  struct Case {
    std::shared_ptr<const umbra::theme::ThemeLayout> layout;
    float pointer_above;
    float pointer_below;
    float touch_above;
    float touch_below;
  };
  auto split = std::make_shared<umbra::theme::ThemeLayout>(
      *testing::ExampleLayout("slate", "two_row"));
  for (umbra::theme::LayoutRegion& region : split->regions) {
    if (region.name == "bottom") {
      const umbra::theme::LayoutRow above = region.rows.back();
      region.rows.insert(region.rows.begin(), above);
    }
  }
  const std::array<Case, 4> cases{
      {{.layout = testing::ExampleLayout("thread", "inline"),
        .pointer_above = 14,
        .pointer_below = 14,
        .touch_above = 26,
        .touch_below = 14},
       {.layout = testing::ExampleLayout("slate", "two_row"),
        .pointer_above = 14,
        .pointer_below = 14,
        .touch_above = 26,
        .touch_below = 14},
       {.layout = split,
        .pointer_above = 14,
        .pointer_below = 14,
        .touch_above = 12,
        .touch_below = 16},
       {.layout = testing::ExampleLayout("harbour", "edge"),
        .pointer_above = 14,
        .pointer_below = 0,
        .touch_above = 46,
        .touch_below = 0}}};
  configure_ = [](umbra::ui::UiConfig& config) {
    config.control_spacing = umbra::ui::ControlSpacing{.gap_px = 16,
                                                       .button_gap_px = 20,
                                                       .row_gap_px = 12,
                                                       .side_px = 20,
                                                       .bottom_px = 14};
  };
  for (const Case& item : cases) {
    theme_layout_ = item.layout;
    for (const bool touch : {false, true}) {
      volume_touch_ = touch;
      const Layout layout = Compute(testing::Playing, Size{960, 540});
      const ControlLayout* const seek =
          layout.Find(umbra::ui::ControlId::kSeekBar);
      ASSERT_NE(seek, nullptr);
      EXPECT_FLOAT_EQ(seek->track.y - seek->hit.y,
                      touch ? item.touch_above : item.pointer_above)
          << item.layout->name << touch;
      EXPECT_FLOAT_EQ(seek->hit.Bottom() - seek->track.Bottom(),
                      touch ? item.touch_below : item.pointer_below)
          << item.layout->name << touch;
    }
  }
}

TEST_F(LayoutTest, ThemedSpacingNarrowsTheProgressBeforeItWrapsTheRow) {
  theme_layout_ = testing::ExampleLayout("thread", "inline");
  configure_ = [](umbra::ui::UiConfig& config) {
    config.control_spacing = umbra::ui::ControlSpacing{.gap_px = 16,
                                                       .button_gap_px = 16,
                                                       .row_gap_px = 12,
                                                       .side_px = 150,
                                                       .bottom_px = 14};
  };
  const Layout layout = Compute(testing::Playing, Size{640, 360});
  const ControlLayout* const seek = layout.Find(umbra::ui::ControlId::kSeekBar);
  const ControlLayout* const play =
      layout.Find(umbra::ui::ControlId::kPlayPause);
  ASSERT_NE(seek, nullptr);
  ASSERT_NE(play, nullptr);
  EXPECT_FLOAT_EQ(seek->track.Centre().y, play->icon.Centre().y);
  EXPECT_LT(seek->track.width, 3 * style_.target);
  EXPECT_GE(seek->track.width, style_.target);
}

TEST_F(LayoutTest, TheCentrePlayButtonFollowsTheWidthAndTheInput) {
  theme_layout_ = testing::ExampleLayout("thread", "inline");
  const auto place = [this](umbra::ui::CentrePlay kind, Size viewport) {
    configure_ = [kind](umbra::ui::UiConfig& config) {
      config.centre_play = kind;
    };
    return Compute(testing::Paused, viewport).centre_play;
  };
  using umbra::ui::CentrePlay;
  EXPECT_FALSE(place(CentrePlay::kNone, {960, 540}));
  EXPECT_FALSE(place(CentrePlay::kBare, {339, 191}));
  struct Case {
    CentrePlay kind = CentrePlay::kNone;
    Size viewport;
    float box = 0;
    float icon = 0;
    float centre = 0;
  };
  for (const Case& item : {
           Case{.kind = CentrePlay::kBare,
                .viewport = {960, 540},
                .box = 72,
                .icon = 72,
                .centre = 270},
           Case{.kind = CentrePlay::kDisc,
                .viewport = {960, 540},
                .box = 72,
                .icon = 36,
                .centre = 270},
           Case{.kind = CentrePlay::kBare,
                .viewport = {600, 400},
                .box = 56,
                .icon = 54,
                .centre = 200},
           Case{.kind = CentrePlay::kGlass,
                .viewport = {600, 400},
                .box = 56,
                .icon = 30,
                .centre = 200},
           Case{.kind = CentrePlay::kBare,
                .viewport = {400, 300},
                .box = 56,
                .icon = 52,
                .centre = 123},
       }) {
    SCOPED_TRACE(item.viewport.width);
    const auto button = place(item.kind, item.viewport);
    ASSERT_TRUE(button.has_value());
    EXPECT_TRUE(button->shown);
    EXPECT_TRUE(button->pressable);
    EXPECT_EQ(button->icon_id, IconId::kPlay);
    EXPECT_FLOAT_EQ(button->box.width, item.box);
    EXPECT_FLOAT_EQ(button->icon.width, item.icon);
    EXPECT_FLOAT_EQ(button->box.Centre().x, item.viewport.width / 2);
    EXPECT_NEAR(button->box.Centre().y, item.centre, 0.01F);
  }
  const auto playing = Compute(testing::Playing, Size{960, 540}).centre_play;
  ASSERT_TRUE(playing.has_value());
  EXPECT_FALSE(playing->shown);
  EXPECT_FALSE(playing->pressable);
}

TEST_F(LayoutTest, LastInputPlacesOnePauseControlAtEveryWidth) {
  using namespace umbra::ui;
  theme_layout_ = testing::ExampleLayout("thread", "inline");
  for (const float width : {240, 300, 340, 400, 560, 960}) {
    for (const InputKind kind :
         {InputKind::kPointer, InputKind::kTouch, InputKind::kRemote}) {
      SCOPED_TRACE(width);
      SCOPED_TRACE(static_cast<int>(kind));
      configure_ = [kind](UiConfig& config) {
        config.layout = kind == InputKind::kRemote
                            ? umbra::ui::Layout::kTv
                            : umbra::ui::Layout::kDesktop;
        config.centre_play = CentrePlay::kBare;
        config.control_spacing = ControlSpacing{.gap_px = 16,
                                                .button_gap_px = 20,
                                                .row_gap_px = 12,
                                                .side_px = 20,
                                                .bottom_px = 14};
      };
      const Size size{width, width * 9 / 16};
      auto layout = Compute(testing::Playing, size);
      harness_->Send(UseInput{.kind = kind});
      harness_->Send(ShowControls{});
      snapshot_ = harness_->Snapshot();
      layout = Relayout(size);
      const auto* play = layout.Find(ControlId::kPlayPause);
      const bool centre = kind == InputKind::kTouch && width >= 340;
      EXPECT_EQ(play == nullptr, centre);
      ASSERT_EQ(layout.centre_play && layout.centre_play->pressable, centre);
      for (auto control = layout.controls.begin();
           control != layout.controls.end(); ++control) {
        for (auto other = std::next(control); other != layout.controls.end();
             ++other) {
          EXPECT_TRUE(control->icon.Intersected(other->icon).Empty())
              << static_cast<int>(control->id) << " and "
              << static_cast<int>(other->id);
        }
      }
      const AccessibilityTree tree =
          BuildAccessibilityTree({.view_model = snapshot_.get(),
                                  .layout = &layout,
                                  .catalogue = &catalogue_});
      const auto is_pause = [](const AccessibleNode& node) {
        return node.name == "Pause" && !node.offscreen;
      };
      ASSERT_EQ(std::ranges::count_if(tree.nodes, is_pause), 1);
      const auto pause = std::ranges::find_if(tree.nodes, is_pause);
      EXPECT_TRUE(pause->Supports(AccessibleAction::kPress));
      if (centre) {
        EXPECT_EQ(pause->bounds, layout.centre_play->box);
        for (const auto& control : layout.controls) {
          EXPECT_TRUE(layout.centre_play->box.Intersected(control.icon).Empty())
              << static_cast<int>(control.id);
        }
        harness_->Send(Waiting{});
        harness_->AdvanceMillis(600);
        snapshot_ = harness_->Snapshot();
        layout = Relayout(size);
        ASSERT_TRUE(layout.spinner);
        ASSERT_TRUE(layout.centre_play);
        EXPECT_TRUE(layout.centre_play->pressable);
        EXPECT_TRUE(layout.centre_play->loading);
      } else {
        ASSERT_NE(play, nullptr);
        EXPECT_EQ(pause->bounds, play->hit);
        EXPECT_EQ(layout.HitTest(play->icon.Centre()), ControlId::kPlayPause);
      }
      harness_->Send(UseInput{.kind = InputKind::kPointer});
      harness_->Send(KeyboardInput{.intent = FocusTraverse{}});
      snapshot_ = harness_->Snapshot();
      layout = Relayout(size);
      ASSERT_TRUE(snapshot_->focus.target);
      EXPECT_NE(layout.Find(*snapshot_->focus.target), nullptr);
      harness_->Send(FocusControl{.id = ControlId::kPlayPause});
      snapshot_ = harness_->Snapshot();
      layout = Relayout(size);
      const auto* focused = layout.Find(ControlId::kPlayPause);
      ASSERT_NE(focused, nullptr);
      FrameInput input;
      input.view_model = snapshot_.get();
      input.layout = &layout;
      input.style = &style_;
      input.shaper = &Shaper();
      input.catalogue = &catalogue_;
      input.chrome_alpha = 1;
      input.viewport = size;
      input.reduced_motion = true;
      const DrawList frame = Compose(input);
      EXPECT_TRUE(std::ranges::any_of(
          frame.Commands(), [&](const DrawCommand& command) {
            const auto* box = std::get_if<RoundedRectCommand>(&command);
            return box != nullptr && box->radius > 0 &&
                   box->rect.Contains(focused->icon.Centre()) &&
                   (box->fill == style_.focus_ring ||
                    (box->border_width > 0 &&
                     box->border == style_.focus_ring));
          }));
    }
  }
}

TEST(InputTranslatorTest, TouchPlayPauseCancelsItsFirstToggleBeforeSeeking) {
  Layout layout;
  layout.viewport = Size{640, 360};
  layout.touch_picture_play_pause = true;
  InputTranslator translator;
  const std::vector<std::string> devices{"touch"};
  SDL_Event event{};
  event.button.which = SDL_TOUCH_MOUSEID;
  event.button.button = SDL_BUTTON_LEFT;
  event.button.x = 480;
  event.button.y = 30;
  const auto tap = [&](std::uint8_t count) {
    event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    event.button.clicks = count;
    static_cast<void>(
        translator.Translate(event, layout, true, false, devices));
    return Release(translator, event, layout, true, devices);
  };
  EXPECT_TRUE(Contains<umbra::ui::TogglePlay>(tap(1)));
  const auto second = tap(2);
  ASSERT_EQ(second.size(), 2U);
  EXPECT_TRUE(Contains<umbra::ui::TogglePlay>(second));
  EXPECT_TRUE(Contains<umbra::ui::SeekSteps>(second));
}

TEST(InputTranslatorTest, OnlyFocusNavigationShowsKeyboardFocus) {
  Layout layout;
  InputTranslator translator;
  SDL_Event event{};
  event.type = SDL_EVENT_KEY_DOWN;
  event.key.key = SDLK_RIGHT;
  static_cast<void>(translator.Translate(event, layout, true, false, {}));
  EXPECT_FALSE(translator.GetInteraction().keyboard);
  event.key.key = SDLK_TAB;
  static_cast<void>(translator.Translate(event, layout, true, false, {}));
  EXPECT_TRUE(translator.GetInteraction().keyboard);
  event.type = SDL_EVENT_FINGER_DOWN;
  static_cast<void>(translator.Translate(event, layout, true, false, {}));
  EXPECT_FALSE(translator.GetInteraction().keyboard);
  layout.menu.emplace();
  event.type = SDL_EVENT_KEY_DOWN;
  event.key.key = SDLK_DOWN;
  static_cast<void>(translator.Translate(event, layout, true, false, {}));
  EXPECT_TRUE(translator.GetInteraction().keyboard);
  event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  static_cast<void>(translator.Translate(event, layout, true, false, {}));
  EXPECT_FALSE(translator.GetInteraction().keyboard);
}

TEST_F(LayoutTest, AnIdleSourceWithPlayEnabledShowsTheCentrePlayAndNoSpinner) {
  configure_ = [](umbra::ui::UiConfig& config) {
    config.centre_play = umbra::ui::CentrePlay::kBare;
  };
  auto idle_with_source = [](umbra::ui::Harness& harness) {
    harness.Send(umbra::ui::EngineEvent{
        umbra::ui::LoadStarted{.paused = true, .loading = false}});
  };
  const Layout layout = Compute(idle_with_source, Size{960, 540});
  EXPECT_FALSE(layout.spinner.has_value());
  ASSERT_TRUE(layout.centre_play.has_value());
  EXPECT_TRUE(layout.centre_play->shown);
  EXPECT_TRUE(layout.centre_play->pressable);
  EXPECT_EQ(layout.centre_play->icon_id, IconId::kPlay);
}

TEST_F(LayoutTest, AButtonTakesAPointItSharesWithTheSeekBar) {
  Layout layout;
  ControlLayout seek;
  seek.id = umbra::ui::ControlId::kSeekBar;
  seek.hit = Rect{0, 0, 200, 44};
  ControlLayout play;
  play.hit = Rect{0, 26, 44, 44};
  layout.controls = {seek, play};
  EXPECT_EQ(layout.HitTest(Point{20, 30}), umbra::ui::ControlId::kPlayPause);
  EXPECT_EQ(layout.HitTest(Point{100, 30}), umbra::ui::ControlId::kSeekBar);
}

TEST(TimeTextTest, EachModeChoosesWhatTheTwoItemsShow) {
  using umbra::ui::TimeMode;
  umbra::ui::SeekBarSection seek_bar;
  seek_bar.duration_known = true;
  seek_bar.duration_us = 100'000'000;
  const StringCatalogue english(Locale::kEnglish);
  const auto text = [&](TimeMode mode, TimeSide side, bool combined) {
    return TimeText(seek_bar, mode, side, combined, 25'000'000, english, false);
  };
  EXPECT_EQ(text(TimeMode::kElapsedTotal, TimeSide::kPrimary, true),
            "0:25 / 1:40");
  EXPECT_EQ(text(TimeMode::kElapsedTotal, TimeSide::kPrimary, false),
            "0:25 / 1:40");
  EXPECT_EQ(text(TimeMode::kElapsedTotal, TimeSide::kSecondary, false), "");
  EXPECT_EQ(text(TimeMode::kElapsedRemaining, TimeSide::kPrimary, true),
            "0:25 / -1:15");
  EXPECT_EQ(text(TimeMode::kSplitTotal, TimeSide::kPrimary, false), "0:25");
  EXPECT_EQ(text(TimeMode::kSplitTotal, TimeSide::kPrimary, true),
            "0:25 / 1:40");
  EXPECT_EQ(text(TimeMode::kSplitRemaining, TimeSide::kSecondary, false),
            "-1:15");
  EXPECT_EQ(text(TimeMode::kRemaining, TimeSide::kPrimary, false), "-1:15");
}

class CaptionsBesideMenuTest : public CaptionControlsTest {
 protected:
  static constexpr Size kWide{960, 540};
  static constexpr float kMenuMiddle = 330;

  CaptionsBesideMenuTest() { settings_menu_ = "panel"; }

  void Start() {
    static_cast<void>(Compute(MenuOpen, kWide));
    Toggle();
  }

  void Toggle() {
    harness_->Send(umbra::ui::Activate{.id = umbra::ui::ControlId::kSettings});
  }

  Rect Box(const std::vector<umbra::player::TextCue>& cues,
           std::int64_t now_us = 0, bool avoid_controls = true) {
    snapshot_ = harness_->Snapshot();
    layout_ = Relayout(kWide);
    FrameInput input;
    input.view_model = snapshot_.get();
    input.layout = &layout_;
    input.style = &style_;
    input.shaper = &Shaper();
    input.catalogue = &catalogue_;
    input.now_us = now_us;
    input.chrome_alpha = 1;
    input.viewport = kWide;
    input.captions = &cues;
    input.media_time_us = 500000;
    input.caption_layout.avoid_controls = avoid_controls;
    input.caption_motions = &motions_;
    input.reduced_motion = reduced_;
    const auto boxes = CaptionBoxes(Compose(input));
    EXPECT_FALSE(boxes.empty());
    return boxes.empty() ? Rect{} : boxes.front();
  }

  CaptionMotions motions_;
  bool reduced_ = false;
};

TEST_F(CaptionsBesideMenuTest, ACaptionSlidesToTheMiddleOfTheFreeRoom) {
  const std::vector cues = {BottomCue("Caption")};
  Start();
  const Rect home = Box(cues);
  EXPECT_NEAR(home.Centre().x, kWide.width / 2, 0.5F);
  Toggle();
  EXPECT_NEAR(Box(cues, 1'000'000).Centre().x, home.Centre().x, 0.5F);
  EXPECT_TRUE(motions_.active);
  const float halfway = Box(cues, 1'040'000).Centre().x;
  EXPECT_GT(halfway, kMenuMiddle);
  EXPECT_LT(halfway, home.Centre().x);
  EXPECT_NEAR(Box(cues, 1'200'000).Centre().x, kMenuMiddle, 0.5F);
  EXPECT_FALSE(motions_.active);
  Toggle();
  EXPECT_NEAR(Box(cues, 2'000'000).Centre().x, kMenuMiddle, 0.5F);
  EXPECT_NEAR(Box(cues, 2'200'000).Centre().x, home.Centre().x, 0.5F);
}

TEST_F(CaptionsBesideMenuTest, ALongCaptionWrapsInTheFreeRoom) {
  restyle_ = UseBaseTokenMetrics;
  const std::vector cues = {BottomCue(
      "The light goes behind the ridge, and the valley waits for the "
      "first cold wind of the evening to come down from the snow above "
      "the old mill")};
  Start();
  const Rect home = Box(cues);
  Toggle();
  static_cast<void>(Box(cues));
  const Rect beside = Box(cues, 1'000'000);
  EXPECT_GT(beside.height, home.height);
  EXPECT_NEAR(beside.Centre().x, kMenuMiddle, 0.5F);
  EXPECT_GE(beside.x, 0);
  ASSERT_TRUE(layout_.menu.has_value());
  EXPECT_LE(beside.Right(), layout_.menu->panel.x);
}

TEST_F(CaptionsBesideMenuTest, ReducedMotionMovesTheCaptionAtOnce) {
  const std::vector cues = {BottomCue("Caption")};
  reduced_ = true;
  Start();
  static_cast<void>(Box(cues));
  Toggle();
  EXPECT_NEAR(Box(cues, 1'000'000).Centre().x, kMenuMiddle, 0.5F);
  EXPECT_FALSE(motions_.active);
}

TEST_F(CaptionsBesideMenuTest, ACaptionStaysWhenItNeedNotAvoidControls) {
  const std::vector cues = {BottomCue("Caption")};
  Start();
  Toggle();
  EXPECT_NEAR(Box(cues, 0, false).Centre().x, kWide.width / 2, 0.5F);
}

TEST_F(CaptionsBesideMenuTest, AMenuWithoutAStyleLeavesTheCaptionInTheMiddle) {
  const std::vector cues = {BottomCue("Caption")};
  settings_menu_ = "";
  Start();
  Toggle();
  static_cast<void>(Box(cues));
  ASSERT_TRUE(layout_.menu.has_value());
  EXPECT_NEAR(Box(cues, 1'000'000).Centre().x, kWide.width / 2, 0.5F);
}

class MenuMotionTest : public LayoutTest {
 protected:
  MenuMotionTest() { settings_menu_ = "panel"; }

  void Start(void (*scenario)(umbra::ui::Harness&), Size viewport) {
    viewport_ = viewport;
    static_cast<void>(Compute(scenario, viewport));
    motion_.SetTracks(tracks_);
    Follow(0);
  }

  void Follow(std::int64_t now_us, bool reduced = false) {
    snapshot_ = harness_->Snapshot();
    layout_ = Relayout(viewport_);
    motion_.Follow(*snapshot_, layout_, now_us, reduced);
  }

  void Toggle(std::int64_t now_us, bool reduced = false) {
    harness_->Send(umbra::ui::Activate{.id = umbra::ui::ControlId::kSettings});
    Follow(now_us, reduced);
  }

  static void WithMenu(umbra::ui::Harness& harness) {
    MenuOpen(harness);
    harness.Send(umbra::ui::Activate{.id = umbra::ui::ControlId::kSettings});
  }

  Size viewport_;
  Layout layout_;
  MenuMotion motion_;
  MenuMotionTracks tracks_{
      .open = true, .page = true, .choice = true, .close = true};
};

TEST_F(MenuMotionTest, ThePanelGrowsOutOfTheGearAndShrinksBack) {
  Start(WithMenu, Size{960, 540});
  ASSERT_FALSE(layout_.menu.has_value());
  Toggle(0);
  ASSERT_TRUE(layout_.menu.has_value());
  const Rect panel = layout_.menu->panel;
  const auto* gear = layout_.Find(umbra::ui::ControlId::kSettings);
  ASSERT_NE(gear, nullptr);
  const MenuPose first = motion_.PoseAt(0);
  EXPECT_NEAR(first.scale, 0.9F, 0.01F);
  EXPECT_NEAR(first.opacity, 0, 0.01F);
  EXPECT_NEAR(first.gear_turn, -45, 0.01F);
  EXPECT_NEAR(panel.x + (first.origin * panel.width), gear->icon.Centre().x,
              0.01F);
  EXPECT_FALSE(first.shows_covered);
  EXPECT_TRUE(motion_.Active(219'000));
  EXPECT_FALSE(motion_.Active(220'000));
  const MenuPose open = motion_.PoseAt(220'000);
  EXPECT_NEAR(open.scale, 1, 0.01F);
  EXPECT_NEAR(open.opacity, 1, 0.01F);
  EXPECT_NEAR(open.gear_turn, 0, 0.01F);
  Follow(300'000);
  Toggle(400'000);
  ASSERT_FALSE(layout_.menu.has_value());
  const MenuPose closing = motion_.PoseAt(400'000);
  ASSERT_NE(closing.leaving, nullptr);
  EXPECT_EQ(closing.leaving->panel, panel);
  EXPECT_NEAR(closing.opacity, 1, 0.01F);
  EXPECT_NEAR(closing.gear_turn, 45, 0.01F);
  const MenuPose late = motion_.PoseAt(509'000);
  EXPECT_LT(late.opacity, 0.1F);
  EXPECT_NEAR(late.scale, 0.94F, 0.01F);
  EXPECT_EQ(motion_.PoseAt(510'000).leaving, nullptr);
}

void AsListMenu(umbra::ui::UiConfig& config) {
  config.themed_menu = true;
  config.list_menu = true;
}

void ExpectEvenSides(const MenuRowLayout& row, float space) {
  const float width = row.label.shaped.advance * row.label.font_size;
  const float before = row.label.origin.x - row.hit.x;
  const float after = row.hit.Right() - row.label.origin.x - width;
  EXPECT_NEAR(before, space, 1.0F / 32) << row.label.text;
  EXPECT_NEAR(after, space, 1.0F / 32) << row.label.text;
}

TEST_F(LayoutTest, AListMenuStandsCategoriesBesideChoicesOverTheWholePlayer) {
  settings_menu_ = "list";
  for (const bool mirrored : {false, true}) {
    SCOPED_TRACE(mirrored);
    const Layout layout =
        Compute(MenuOpen, Size{960.0F, 540.0F}, {},
                mirrored ? Locale::kPseudoMirrored : Locale::kEnglish);
    ASSERT_TRUE(layout.menu.has_value());
    EXPECT_TRUE(layout.menu->full_player);
    EXPECT_EQ(layout.menu->panel, (Rect{0, 0, 960, 540}));
    int categories = 0;
    int choices = 0;
    for (const MenuRowLayout& row : layout.menu->rows) {
      EXPECT_NEAR(row.hit.height, 29.6F, 1.0F / 64);
      if (row.category) {
        ++categories;
        EXPECT_NEAR(mirrored ? row.hit.x : row.hit.Right(),
                    mirrored ? 264.0F : 696.0F, 1.0F / 32);
        ExpectEvenSides(row, 10);
        ASSERT_TRUE(row.press.has_value());
        EXPECT_NEAR(row.press->width, row.hit.width + 34, 1.0F / 32);
        EXPECT_NEAR(mirrored ? row.press->x : row.press->Right(),
                    mirrored ? 264.0F : 696.0F, 1.0F / 32);
        EXPECT_FALSE(row.check.has_value());
      } else {
        ++choices;
        EXPECT_EQ(row.hit.x, mirrored ? 50.0F : 710.0F);
        EXPECT_EQ(row.hit.width, 200.0F);
        EXPECT_FALSE(row.highlighted);
        EXPECT_TRUE(row.check.has_value());
      }
    }
    EXPECT_GT(categories, 1);
    EXPECT_GT(choices, 0);
    ASSERT_TRUE(layout.menu->close.has_value());
    EXPECT_EQ(layout.menu->close->hit.Centre().x, mirrored ? 27.0F : 933.0F);
  }
}

TEST_F(LayoutTest, AMiniListStartsAtTheLeadingEdgeAndGivesChoicesTheRest) {
  settings_menu_ = "list";
  configure_ = AsListMenu;
  for (const Locale locale : {Locale::kEnglish, Locale::kPseudoMirrored}) {
    const bool mirrored = locale == Locale::kPseudoMirrored;
    const Layout layout = Compute(MenuOpen, Size{240.0F, 135.0F}, {}, locale);
    ASSERT_TRUE(layout.menu.has_value());
    float leading = 240;
    for (const MenuRowLayout& row : layout.menu->rows) {
      if (row.category) {
        leading =
            std::min(leading, mirrored ? 240 - row.hit.Right() : row.hit.x);
        EXPECT_LE(row.hit.width, 90);
        ExpectEvenSides(row, 10);
      } else {
        EXPECT_NEAR(mirrored ? row.hit.x : 240 - row.hit.Right(), 4, 1.0F / 32);
        EXPECT_GE(row.hit.width, 142);
      }
    }
    EXPECT_NEAR(leading, 4, 1.0F / 32);
  }
}

TEST_F(LayoutTest, AListOnATelevisionKeepsItsSizeAndPadsItsRows) {
  settings_menu_ = "list";
  configure_ = [](umbra::ui::UiConfig& config) {
    AsListMenu(config);
    config.layout = umbra::ui::Layout::kTv;
  };
  const Layout layout = Compute(MenuOpen, Size{960.0F, 540.0F});
  ASSERT_TRUE(layout.menu.has_value());
  int categories = 0;
  for (const MenuRowLayout& row : layout.menu->rows) {
    EXPECT_NEAR(row.hit.height, 31.6F, 1.0F / 64);
    EXPECT_EQ(row.label.font_size, 16.0F);
    if (row.category) {
      ++categories;
      EXPECT_NEAR(row.hit.Right(), 704.0F, 1.0F / 32);
      ExpectEvenSides(row, 13);
    } else {
      EXPECT_EQ(row.hit.x, 720.0F);
      EXPECT_EQ(row.hit.width, 200.0F);
    }
  }
  EXPECT_GT(categories, 1);
  ASSERT_TRUE(layout.menu->close.has_value());
  EXPECT_EQ(layout.menu->close->hit.Centre().x, 933.0F);
}

TEST_F(LayoutTest, AListRingsOnlyTheKeyboardsRowInsideItsEdge) {
  settings_menu_ = "list";
  configure_ = AsListMenu;
  const Layout layout = Compute(MenuOpen, Size{960.0F, 540.0F});
  ASSERT_TRUE(layout.menu.has_value());
  const auto focused =
      std::ranges::find(layout.menu->rows, true, &MenuRowLayout::highlighted);
  ASSERT_NE(focused, layout.menu->rows.end());
  for (const bool keyboard : {false, true}) {
    SCOPED_TRACE(keyboard);
    Interaction interaction;
    EXPECT_FALSE(interaction.keyboard);
    interaction.keyboard = keyboard;
    interaction.menu_row = 1;
    DrawList list;
    PaintListMenu(list, *layout.menu, style_, interaction, 1, MenuPageMotion{});
    std::vector<RoundedRectCommand> rings;
    for (const DrawCommand& command : list.Commands()) {
      const auto* shape = std::get_if<RoundedRectCommand>(&command);
      if (shape != nullptr && shape->border_width > 0) {
        rings.push_back(*shape);
      }
    }
    ASSERT_EQ(rings.size(), keyboard ? 1U : 0U);
    if (keyboard) {
      EXPECT_EQ(rings.front().rect, focused->hit);
      EXPECT_EQ(rings.front().radius, 11);
      EXPECT_EQ(rings.front().border_width, 2);
    }
  }
}

TEST_F(LayoutTest, AListOptionWinsWhereACategoryReachesIt) {
  settings_menu_ = "list";
  for (const Locale locale : {Locale::kEnglish, Locale::kPseudoMirrored}) {
    SCOPED_TRACE(static_cast<int>(locale));
    configure_ = AsListMenu;
    const Layout layout = Compute(MenuOpen, Size{400.0F, 225.0F}, {}, locale);
    ASSERT_TRUE(layout.menu.has_value());
    int options = 0;
    for (std::size_t index = 0; index < layout.menu->rows.size(); ++index) {
      const MenuRowLayout& row = layout.menu->rows[index];
      if (row.category) {
        continue;
      }
      ++options;
      for (const float x : {row.hit.x + 0.5F, row.hit.Right() - 0.5F}) {
        EXPECT_EQ(layout.menu->HitRow(Point{x, row.hit.Centre().y}), index);
      }
    }
    EXPECT_GT(options, 1);
  }
}

TEST_F(LayoutTest, TouchKeepsTheSpeakerTheSameDistanceFromPlay) {
  using umbra::ui::ControlId;
  volume_touch_ = true;
  for (const int button_gap : {18, 26}) {
    configure_ = [button_gap](umbra::ui::UiConfig& config) {
      config.control_spacing =
          umbra::ui::ControlSpacing{.gap_px = 16,
                                    .button_gap_px = button_gap,
                                    .row_gap_px = 12,
                                    .side_px = 20,
                                    .bottom_px = 14,
                                    .captions_px = 80};
    };
    for (const Size viewport : {Size{960, 540}, Size{400, 225}}) {
      SCOPED_TRACE(viewport.width);
      const Layout layout = Compute(testing::Playing, viewport);
      const ControlLayout* play = layout.Find(ControlId::kPlayPause);
      const ControlLayout* mute = layout.Find(ControlId::kMute);
      ASSERT_NE(play, nullptr);
      ASSERT_NE(mute, nullptr);
      EXPECT_FLOAT_EQ(mute->icon.Centre().x - play->icon.Centre().x, 47.0F);
      EXPECT_TRUE(play->hit.Intersected(mute->hit).Empty());
      EXPECT_GE(mute->hit.width, 44.0F);
    }
  }
}

TEST_F(LayoutTest, AListShadeEasesWithoutAnEdge) {
  settings_menu_ = "list";
  configure_ = AsListMenu;
  const Layout layout = Compute(MenuOpen, Size{960.0F, 540.0F});
  ASSERT_TRUE(layout.menu.has_value());
  DrawList list;
  PaintListMenu(list, *layout.menu, style_, Interaction{}, 1, MenuPageMotion{});
  std::vector<float> opacity;
  for (const DrawCommand& command : list.Commands()) {
    const auto* shape = std::get_if<RoundedRectCommand>(&command);
    if (shape != nullptr && shape->rect.height == 540) {
      opacity.push_back(shape->fill.alpha);
    }
  }
  ASSERT_EQ(opacity.size(), 240U);
  EXPECT_NEAR(opacity.front(), 0.1F, 0.005F);
  EXPECT_NEAR(opacity[120], 0.76F, 0.01F);
  EXPECT_NEAR(opacity.back(), 0.93F, 0.001F);
  for (std::size_t index = 2; index < opacity.size(); ++index) {
    const float step = opacity[index] - opacity[index - 1];
    const float before = opacity[index - 1] - opacity[index - 2];
    EXPECT_GE(step, 0) << index;
    EXPECT_LT(std::abs(step - before), 0.003F) << index;
  }
}

TEST_F(LayoutTest, AListDrawsOnlyItsChosenRowsBold) {
  settings_menu_ = "list";
  configure_ = AsListMenu;
  const Layout layout = Compute(MenuOpen, Size{960.0F, 540.0F});
  ASSERT_TRUE(layout.menu.has_value());
  DrawList list;
  PaintListMenu(list, *layout.menu, style_, Interaction{}, 1, MenuPageMotion{});
  int bold_rows = 0;
  int plain_rows = 0;
  for (const MenuRowLayout& row : layout.menu->rows) {
    SCOPED_TRACE(row.label.text);
    int glyphs = 0;
    for (const DrawCommand& command : list.Commands()) {
      const auto* glyph = std::get_if<GlyphCommand>(&command);
      if (glyph != nullptr && row.hit.Contains(glyph->origin)) {
        ++glyphs;
        EXPECT_EQ(glyph->style.bold, row.selected);
      }
    }
    EXPECT_GT(glyphs, 0);
    ++(row.selected ? bold_rows : plain_rows);
  }
  EXPECT_GT(bold_rows, 0);
  EXPECT_GT(plain_rows, 0);
}

void PluginPanelOpen(umbra::ui::Harness& harness) {
  testing::Playing(harness);
  auto root = std::make_shared<umbra::ui::MenuNode>();
  root->id = "quiz";
  root->label_key = "menu.literal";
  root->label_args = {{.name = "text", .value = std::string("Quiz")}};
  root->kind = umbra::ui::MenuItemKind::kSubmenu;
  for (const std::string_view name : {"Yes", "No"}) {
    umbra::ui::MenuNode choice;
    choice.id = std::string(name);
    choice.label_key = "menu.literal";
    choice.label_args = {{.name = "text", .value = std::string(name)}};
    choice.kind = umbra::ui::MenuItemKind::kChoice;
    choice.selected = name == "Yes";
    root->children.push_back(std::move(choice));
  }
  harness.Send(umbra::ui::OpenPluginPanel{.root = std::move(root)});
}

std::shared_ptr<const umbra::ui::ViewModel> AsSettingsPage(
    const umbra::ui::ViewModel& plugin, bool nested = false) {
  auto snapshot = std::make_shared<umbra::ui::ViewModel>(plugin);
  auto root = std::make_shared<umbra::ui::MenuNode>();
  root->kind = umbra::ui::MenuItemKind::kSubmenu;
  if (nested) {
    umbra::ui::MenuNode section;
    section.kind = umbra::ui::MenuItemKind::kSubmenu;
    section.children.push_back(*plugin.menu.root);
    root->children.push_back(std::move(section));
  } else {
    root->children.push_back(*plugin.menu.root);
  }
  snapshot->menu.root = std::move(root);
  snapshot->menu.plugin = false;
  snapshot->menu.path =
      nested ? std::vector<std::uint32_t>{0, 0} : std::vector<std::uint32_t>{0};
  return snapshot;
}

void ExpectSameMenuLook(const MenuLayout& plugin, const MenuLayout& settings) {
  ASSERT_TRUE(plugin.look && settings.look);
  EXPECT_EQ(plugin.panel, settings.panel);
  EXPECT_EQ(plugin.full_player, settings.full_player);
  EXPECT_EQ(plugin.look->kind, settings.look->kind);
  EXPECT_EQ(plugin.look->corner, settings.look->corner);
  EXPECT_EQ(plugin.look->opacity, settings.look->opacity);
  EXPECT_EQ(plugin.look->scale, settings.look->scale);
  EXPECT_EQ(plugin.look->list_top, settings.look->list_top);
  EXPECT_EQ(plugin.look->captions_aside, settings.look->captions_aside);
  EXPECT_EQ(plugin.look->television, settings.look->television);
  ASSERT_EQ(plugin.close.has_value(), settings.close.has_value());
  if (plugin.close) {
    EXPECT_EQ(plugin.close->hit, settings.close->hit);
    EXPECT_EQ(plugin.close->icon, settings.close->icon);
  }
}

void ExpectSameMenuRow(const MenuRowLayout& plugin,
                       const MenuRowLayout& settings) {
  EXPECT_EQ(plugin.hit, settings.hit);
  EXPECT_EQ(plugin.label.origin, settings.label.origin);
  EXPECT_EQ(plugin.label.font_size, settings.label.font_size);
  EXPECT_EQ(plugin.label.text, settings.label.text);
  EXPECT_EQ(plugin.highlighted, settings.highlighted);
  EXPECT_EQ(plugin.header, settings.header);
  EXPECT_EQ(plugin.selected, settings.selected);
  EXPECT_EQ(plugin.check, settings.check);
  ASSERT_EQ(plugin.leading.has_value(), settings.leading.has_value());
  if (plugin.leading) {
    EXPECT_EQ(plugin.leading->icon, settings.leading->icon);
    EXPECT_EQ(plugin.leading->box, settings.leading->box);
  }
}

TEST_F(LayoutTest, APlugInPanelMatchesADawnSettingsPage) {
  const auto dawn = OpenDesktopTheme(
      ThemeRequest{.id = "cat.lux.theme.dawn", .options = {}, .layout = {}});
  ASSERT_TRUE(dawn.ok()) << dawn.status();
  ASSERT_FALSE(dawn->fell_back);
  const auto style = StyleOf(*dawn->feed, umbra::theme::Palette::kSrgb);
  ASSERT_TRUE(style.ok()) << style.status();
  ASSERT_EQ(style->settings_menu, "panel");
  settings_menu_ = style->settings_menu;
  theme_layout_ = dawn->layout;
  restyle_ = [&style](Style& target, const umbra::theme::Selection&) {
    target = *style;
  };
  for (const auto& [viewport, mode] :
       {std::pair{Size{960, 540}, umbra::ui::Layout::kDesktop},
        std::pair{Size{400, 225}, umbra::ui::Layout::kMobile},
        std::pair{Size{330, 587}, umbra::ui::Layout::kMobile},
        std::pair{Size{1920, 1080}, umbra::ui::Layout::kTv}}) {
    SCOPED_TRACE(viewport.width);
    configure_ = [mode](umbra::ui::UiConfig& config) { config.layout = mode; };
    const Layout plugin = Compute(PluginPanelOpen, viewport);
    snapshot_ = AsSettingsPage(*snapshot_);
    const Layout settings = Relayout(viewport);
    ASSERT_TRUE(plugin.menu && settings.menu);
    ExpectSameMenuLook(*plugin.menu, *settings.menu);
    ASSERT_EQ(plugin.menu->rows.size(), 3U);
    ASSERT_EQ(plugin.menu->rows.size(), settings.menu->rows.size());
    EXPECT_TRUE(plugin.menu->rows.front().header);
    EXPECT_TRUE(plugin.menu->rows[1].highlighted);
    for (std::size_t index = 0; index < plugin.menu->rows.size(); ++index) {
      ExpectSameMenuRow(plugin.menu->rows[index], settings.menu->rows[index]);
    }
  }
}

TEST_F(LayoutTest, AListShowsAPlugInPanelAsOneColumnBesideItsTitle) {
  settings_menu_ = "list";
  configure_ = AsListMenu;
  const Layout layout = Compute(PluginPanelOpen, Size{960.0F, 540.0F});
  ASSERT_TRUE(layout.menu.has_value());
  EXPECT_TRUE(layout.menu->full_player);
  ASSERT_TRUE(layout.menu->title.has_value());
  EXPECT_EQ(layout.menu->title->text, "Quiz");
  EXPECT_LT(layout.menu->title->origin.x, 686.0F);
  ASSERT_EQ(layout.menu->rows.size(), 2U);
  for (const MenuRowLayout& row : layout.menu->rows) {
    EXPECT_FALSE(row.category);
    EXPECT_EQ(row.hit.x, 710.0F);
    EXPECT_EQ(row.hit.width, 200.0F);
  }
  EXPECT_TRUE(layout.menu->rows.front().highlighted);
}

TEST_F(LayoutTest, APlugInSharesListSheetAndDrawerSettingsRows) {
  for (const auto& [style, look] :
       {std::pair{"list", MenuLookKind::kList},
        std::pair{"sheet", MenuLookKind::kSheet},
        std::pair{"drawer", MenuLookKind::kDrawer}}) {
    SCOPED_TRACE(style);
    settings_menu_ = style;
    const Size viewport{960, 540};
    const Layout plugin = Compute(PluginPanelOpen, viewport);
    const bool list = look == MenuLookKind::kList;
    snapshot_ = AsSettingsPage(*snapshot_, !list);
    const Layout settings = Relayout(viewport);
    ASSERT_TRUE(plugin.menu && settings.menu && plugin.menu->look);
    EXPECT_EQ(plugin.menu->look->kind, look);
    ExpectSameMenuLook(*plugin.menu, *settings.menu);
    ASSERT_EQ(plugin.menu->rows.size(), list ? 2U : 3U);
    ASSERT_EQ(settings.menu->rows.size(), 3U);
    for (std::size_t index = 0; index < plugin.menu->rows.size(); ++index) {
      ExpectSameMenuRow(plugin.menu->rows[index],
                        settings.menu->rows[index + (list ? 1 : 0)]);
    }
  }
}

TEST_F(LayoutTest, APlugInKeepsItsRolesAndLabelsWhenItsIdsMatchSettings) {
  for (const std::string_view style : {"panel", "list", "sheet", "drawer"}) {
    SCOPED_TRACE(style);
    settings_menu_ = style;
    const Size viewport{330, 587};
    Compute(PluginPanelOpen, viewport);
    auto snapshot = std::make_shared<umbra::ui::ViewModel>(*snapshot_);
    auto root = std::make_shared<umbra::ui::MenuNode>(*snapshot->menu.root);
    umbra::ui::MenuNode submenu = root->children.front();
    submenu.kind = umbra::ui::MenuItemKind::kSubmenu;
    submenu.selected = false;
    submenu.children.push_back(root->children.back());
    root->children.front().id = "quality:auto";
    root->children.front().video = umbra::ui::MenuVideo{.height = 2160};
    root->children.front().group = "menu.quality";
    root->children.back().id = "control:statistics";
    root->children.back().kind = umbra::ui::MenuItemKind::kToggle;
    root->children.back().selected = true;
    root->children.insert(root->children.begin(), std::move(submenu));
    snapshot->menu.root = std::move(root);
    snapshot_ = std::move(snapshot);
    const Layout layout = Relayout(viewport);
    ASSERT_TRUE(layout.menu);
    const auto& rows = layout.menu->rows;
    ASSERT_EQ(rows.size(), style == "list" ? 3U : 4U);
    const MenuRowLayout& choice = rows[rows.size() - 2];
    EXPECT_EQ(choice.label.text, "Yes");
    EXPECT_FALSE(choice.divider || choice.tag || choice.value);
    const MenuRowLayout& toggle = rows.back();
    EXPECT_EQ(toggle.label.text, "No");
    EXPECT_FALSE(toggle.command);
    EXPECT_TRUE(toggle.selected);
    if (style != "list") {
      ASSERT_TRUE(toggle.leading);
      EXPECT_EQ(toggle.leading->icon, IconId::kCheck);
    }
    const AccessibilityTree tree =
        BuildAccessibilityTree({.view_model = snapshot_.get(),
                                .layout = &layout,
                                .catalogue = &catalogue_});
    const AccessibleNode* accessible = tree.Find(kAccessibleMenuItemBase + 2);
    ASSERT_NE(accessible, nullptr);
    EXPECT_EQ(accessible->role, AccessibleRole::kMenuItemCheckbox);
    EXPECT_EQ(accessible->checked, std::optional(true));
  }
}

TEST_F(MenuMotionTest, AListComesFromTheSideOfItsChoicesAndLeavesInOneStep) {
  settings_menu_ = "list";
  for (const bool mirrored : {false, true}) {
    SCOPED_TRACE(mirrored);
    configure_ = [mirrored](umbra::ui::UiConfig& config) {
      AsListMenu(config);
      config.rtl = mirrored;
    };
    motion_ = {};
    Start(WithMenu, Size{960, 540});
    Toggle(0);
    const float side = mirrored ? -1 : 1;
    const MenuPose first = motion_.PoseAt(0);
    EXPECT_EQ(first.scale, 1);
    EXPECT_NEAR(first.opacity, 0, 0.01F);
    EXPECT_NEAR(first.page.categories_shift, side * 22, 0.01F);
    EXPECT_NEAR(first.page.options_shift, side * 34, 0.01F);
    const MenuPose open = motion_.PoseAt(220'000);
    EXPECT_NEAR(open.opacity, 1, 0.01F);
    EXPECT_NEAR(open.page.categories_shift, 0, 0.01F);
    EXPECT_NEAR(open.page.options_shift, 0, 0.01F);
    Follow(300'000);
    Toggle(400'000);
    const MenuPose closing = motion_.PoseAt(455'000);
    ASSERT_NE(closing.leaving, nullptr);
    EXPECT_GT(closing.shift_x * side, 0);
    EXPECT_LT(closing.shift_x * side, 18);
    EXPECT_EQ(motion_.PoseAt(510'000).leaving, nullptr);
  }
}

TEST_F(MenuMotionTest, AListTurnsItsChoicesWithItsCategory) {
  settings_menu_ = "list";
  configure_ = AsListMenu;
  Start(MenuOpen, Size{960, 540});
  harness_->Send(umbra::ui::MenuPick{.index = 1});
  Follow(100'000);
  const MenuPageMotion first = motion_.PoseAt(100'000).page;
  ASSERT_NE(first.past, nullptr);
  ASSERT_TRUE(first.turn_ms.has_value());
  EXPECT_NEAR(first.past_opacity, 1, 0.01F);
  EXPECT_NEAR(motion_.PoseAt(125'000).page.past_opacity, 0.5F, 0.01F);
  EXPECT_EQ(motion_.PoseAt(150'000).page.past, nullptr);
  EXPECT_FALSE(motion_.Active(400'000));
}

TEST_F(MenuMotionTest, CoveredControlsLeaveAndComeBack) {
  Start(WithMenu, Size{400, 225});
  Toggle(0);
  const MenuPose first = motion_.PoseAt(0);
  EXPECT_TRUE(first.shows_covered);
  EXPECT_NEAR(first.covered_opacity, 1, 0.01F);
  EXPECT_NEAR(first.origin, 0.5F, 0.01F);
  EXPECT_NEAR(first.gear_turn, 0, 0.01F);
  const MenuPose gone = motion_.PoseAt(109'999);
  EXPECT_NEAR(gone.covered_opacity, 0, 0.01F);
  EXPECT_NEAR(gone.covered_drop, 8, 0.05F);
  EXPECT_FALSE(motion_.PoseAt(110'000).shows_covered);
  Follow(300'000);
  Toggle(400'000);
  const MenuPose back = motion_.PoseAt(400'000);
  EXPECT_NEAR(back.covered_opacity, 0, 0.01F);
  EXPECT_NEAR(back.covered_drop, 8, 0.01F);
  EXPECT_NEAR(motion_.PoseAt(560'000).covered_opacity, 1, 0.01F);
}

TEST_F(MenuMotionTest, APageComesFromItsSideWhileTheHeightFollows) {
  for (const bool mirrored : {false, true}) {
    SCOPED_TRACE(mirrored);
    configure_ = [mirrored](umbra::ui::UiConfig& config) {
      config.rtl = mirrored;
    };
    motion_ = {};
    Start(MenuOpen, Size{960, 540});
    const float before = layout_.menu->panel.height;
    harness_->Send(umbra::ui::MenuPick{.index = 1});
    Follow(100'000);
    const float after = layout_.menu->panel.height;
    ASSERT_GT(std::abs(after - before), 1);
    const float side = mirrored ? -1 : 1;
    const MenuPageMotion first = motion_.PoseAt(100'000).page;
    EXPECT_NEAR(first.shift, side * 32, 0.01F);
    EXPECT_NEAR(first.opacity, 0, 0.01F);
    ASSERT_NE(first.past, nullptr);
    EXPECT_NEAR(first.past_opacity, 1, 0.01F);
    ASSERT_TRUE(first.height.has_value());
    EXPECT_NEAR(*first.height, before, 0.01F);
    EXPECT_NEAR(motion_.PoseAt(145'000).page.opacity, 0, 0.01F);
    EXPECT_EQ(motion_.PoseAt(150'000).page.past, nullptr);
    EXPECT_FALSE(motion_.PoseAt(290'000).page.height.has_value());
    EXPECT_NEAR(motion_.PoseAt(300'000).page.shift, 0, 0.01F);
    harness_->Send(umbra::ui::MenuBack{});
    Follow(400'000);
    EXPECT_NEAR(motion_.PoseAt(400'000).page.shift, side * -32, 0.01F);
  }
}

TEST_F(MenuMotionTest, ANewCheckMarkGrows) {
  Start(MenuInQuality, Size{960, 540});
  ASSERT_GT(layout_.menu->rows.size(), 2U);
  for (MenuRowLayout& row : layout_.menu->rows) {
    row.selected = false;
  }
  layout_.menu->rows.back().selected = true;
  motion_.Follow(*snapshot_, layout_, 100'000, false);
  const MenuPageMotion first = motion_.PoseAt(100'000).page;
  EXPECT_NEAR(first.check_scale, 0.4F, 0.01F);
  EXPECT_NEAR(first.check_opacity, 0, 0.01F);
  EXPECT_EQ(first.past, nullptr);
  EXPECT_NEAR(motion_.PoseAt(270'000).page.check_scale, 1, 0.01F);
}

TEST_F(MenuMotionTest, NothingMovesWhenReducedOrWithoutAStyle) {
  Start(WithMenu, Size{960, 540});
  Toggle(0, true);
  EXPECT_FALSE(motion_.Active(0));
  EXPECT_NEAR(motion_.PoseAt(0).opacity, 1, 0.01F);
  Toggle(100'000, true);
  EXPECT_EQ(motion_.PoseAt(100'000).leaving, nullptr);
  settings_menu_.clear();
  motion_ = {};
  Start(WithMenu, Size{960, 540});
  Toggle(200'000);
  EXPECT_FALSE(motion_.Active(200'000));
}

TEST_F(MenuMotionTest, EachOmittedTrackLeavesItsEventStill) {
  for (const auto& [omitted, reduced] :
       {std::pair{&MenuMotionTracks::open, false},
        std::pair{&MenuMotionTracks::page, false},
        std::pair{&MenuMotionTracks::choice, false},
        std::pair{&MenuMotionTracks::close, false},
        std::pair{&MenuMotionTracks::open, true}}) {
    tracks_ = {.open = true, .page = true, .choice = true, .close = true};
    tracks_.*omitted = reduced;
    motion_ = {};
    Start(WithMenu, Size{960, 540});
    Toggle(10'000);
    EXPECT_EQ(motion_.Active(10'000), tracks_.open);
    if (reduced) {
      Follow(20'000, true);
      EXPECT_FALSE(motion_.Active(20'000));
    }
    harness_->Send(umbra::ui::MenuPick{.index = 1});
    Follow(300'000, reduced);
    EXPECT_EQ(motion_.Active(300'000), tracks_.page && !reduced);
    ASSERT_TRUE(layout_.menu.has_value());
    ASSERT_GT(layout_.menu->rows.size(), 2U);
    for (MenuRowLayout& row : layout_.menu->rows) {
      row.selected = false;
    }
    layout_.menu->rows.back().selected = true;
    motion_.Follow(*snapshot_, layout_, 600'000, reduced);
    EXPECT_EQ(motion_.Active(600'000), tracks_.choice && !reduced);
    Toggle(900'000, reduced);
    EXPECT_EQ(motion_.Active(900'000), tracks_.close && !reduced);
  }
}

TEST_F(MenuMotionTest, AMenuThatIsOpenInTheFirstFrameStandsStill) {
  Start(MenuOpen, Size{960, 540});
  EXPECT_FALSE(motion_.Active(0));
  EXPECT_NEAR(motion_.PoseAt(0).opacity, 1, 0.01F);
}

TEST_F(LayoutTest, NoMenuPanelIsPlacedWhileTheMenuIsClosed) {
  const Layout layout = Compute(testing::Playing, Size{480, 270});
  EXPECT_FALSE(layout.menu.has_value());
}

TEST_F(LayoutTest, TheMenuPanelSitsAboveTheBandAlignedToTheSettingsButton) {
  restyle_ = UseBaseTokenMetrics;
  const Layout layout = Compute(MenuOpen, Size{620, 270});
  ASSERT_TRUE(layout.menu.has_value());
  const MenuLayout& menu = *layout.menu;
  const ControlLayout* settings = layout.Find(umbra::ui::ControlId::kSettings);
  ASSERT_NE(settings, nullptr);
  EXPECT_LE(menu.panel.Bottom(), layout.band.y);
  EXPECT_FLOAT_EQ(menu.panel.Right(), settings->hit.Right());
  EXPECT_GE(menu.panel.x, 0.0F);
  ASSERT_EQ(menu.rows.size(), 2U);
  const auto target = style_.target;
  for (const MenuRowLayout& row : menu.rows) {
    EXPECT_GE(row.hit.height, target);
    EXPECT_GE(row.hit.x, menu.panel.x);
    EXPECT_LE(row.hit.Right(), menu.panel.Right() + 0.001F);
    EXPECT_FALSE(row.header);
    EXPECT_TRUE(row.marker.has_value());
  }
  EXPECT_TRUE(menu.rows[0].highlighted);
  EXPECT_FALSE(menu.rows[1].highlighted);
  EXPECT_EQ(menu.rows[0].item, 0);
  EXPECT_EQ(menu.rows[1].item, 1);
  EXPECT_EQ(menu.rows[0].label.text, "Audio");
  ASSERT_TRUE(menu.rows[0].value.has_value());
  EXPECT_EQ(menu.rows[0].value->text, "English");
  EXPECT_EQ(menu.rows[1].value->text, "Auto");
}

TEST_F(LayoutTest, TheSettingsPanelHasTheSameWidthAndMarginInEveryWidePlayer) {
  settings_menu_ = "panel";
  for (const float width : {620.0F, 960.0F, 1600.0F}) {
    const Size viewport{width, width * 9 / 16};
    const Layout layout = Compute(MenuOpen, viewport);
    ASSERT_TRUE(layout.menu.has_value());
    const MenuLayout& menu = *layout.menu;
    ASSERT_TRUE(menu.look.has_value());
    EXPECT_FLOAT_EQ(menu.look->corner, 16);
    EXPECT_FLOAT_EQ(menu.panel.width, 286);
    EXPECT_FLOAT_EQ(menu.panel.Right(), width - 16);
    EXPECT_FLOAT_EQ(menu.panel.Bottom(), viewport.height - 72);
    EXPECT_FALSE(menu.close.has_value());
    EXPECT_FALSE(menu.title.has_value());
    ASSERT_EQ(menu.rows.size(), 3U);
    for (const MenuRowLayout& row : menu.rows) {
      EXPECT_FLOAT_EQ(row.hit.x, menu.panel.x + 6);
      EXPECT_FLOAT_EQ(row.hit.width, 274);
      EXPECT_FLOAT_EQ(row.hit.height, 29);
      EXPECT_FLOAT_EQ(row.label.font_size, 13.5F);
      ASSERT_TRUE(row.trailing.has_value());
      EXPECT_EQ(row.trailing->icon, IconId::kChevron);
      EXPECT_FLOAT_EQ(row.trailing->box.Right(), row.hit.Right() - 10);
      EXPECT_FLOAT_EQ(row.trailing->box.width, 17);
    }
    EXPECT_EQ(menu.rows[1].value->text, "Auto");
  }
}

TEST_F(LayoutTest, ASettingsPanelPageHasABackArrowAndACheckAtTheChoice) {
  settings_menu_ = "panel";
  const Layout layout = Compute(MenuInQuality, Size{960, 540});
  ASSERT_TRUE(layout.menu.has_value());
  const MenuLayout& menu = *layout.menu;
  ASSERT_EQ(menu.rows.size(), 5U);
  EXPECT_TRUE(menu.rows[0].header);
  ASSERT_TRUE(menu.rows[0].leading.has_value());
  EXPECT_EQ(menu.rows[0].leading->icon, IconId::kBack);
  EXPECT_FLOAT_EQ(menu.rows[0].leading->box.width, 18);
  EXPECT_FLOAT_EQ(menu.rows[0].hit.height, 32);
  EXPECT_EQ(menu.rows[0].label.text, "Quality");
  ASSERT_TRUE(menu.rows[1].leading.has_value());
  EXPECT_EQ(menu.rows[1].leading->icon, IconId::kCheck);
  EXPECT_FALSE(menu.rows[2].leading.has_value());
  EXPECT_FLOAT_EQ(menu.rows[1].label.origin.x, menu.rows[2].label.origin.x);
  EXPECT_EQ(menu.page, menu.rows[0].target);
}

umbra::ui::TrackCatalogue VideoTracks() {
  using umbra::ui::QualityRange;
  umbra::ui::TrackCatalogue tracks;
  tracks.quality = {
      {.id = "v0", .label = "", .height = 720, .bitrate_bps = 2'500'000},
      {.id = "v1", .label = "", .height = 1080, .bitrate_bps = 5'000'000},
      {.id = "v2",
       .label = "",
       .height = 2160,
       .bitrate_bps = 9'000'000,
       .range = QualityRange::kPq}};
  tracks.quality[2].current = true;
  return tracks;
}

void VideoMenu(umbra::ui::Harness& harness, std::string_view chosen) {
  testing::Playing(harness);
  harness.Send(umbra::ui::SetMenu{
      .root = umbra::ui::BuildPlayerMenu(VideoTracks(), chosen)});
  harness.Send(umbra::ui::Activate{.id = umbra::ui::ControlId::kSettings});
}

const MenuRowLayout& RowNamed(const MenuLayout& menu, std::string_view label) {
  for (const MenuRowLayout& row : menu.rows) {
    if (row.label.text == label) {
      return row;
    }
  }
  ADD_FAILURE() << label;
  return menu.rows.front();
}

TEST_F(LayoutTest, TheQualityAndPictureRowsNameWhatPlays) {
  settings_menu_ = "panel";
  const Layout automatic =
      Compute([](umbra::ui::Harness& harness) { VideoMenu(harness, ""); },
              Size{960, 540});
  ASSERT_TRUE(automatic.menu.has_value());
  const MenuRowLayout& quality = RowNamed(*automatic.menu, "Quality");
  ASSERT_TRUE(quality.value.has_value() && quality.tag.has_value());
  EXPECT_EQ(quality.value->text, "Auto, 2160p");
  EXPECT_EQ(quality.tag->text.text, "HDR");
  EXPECT_FLOAT_EQ(quality.tag->box.height, 15);
  EXPECT_FLOAT_EQ(quality.trailing->box.x - quality.tag->box.Right(), 6);
  EXPECT_NEAR(quality.tag->box.x - quality.value->origin.x -
                  (quality.value->shaped.advance * quality.value->font_size),
              6, 0.01F);
  const MenuRowLayout& picture = RowNamed(*automatic.menu, "Picture");
  ASSERT_TRUE(picture.value.has_value());
  EXPECT_EQ(picture.value->text, "Auto, HDR");
  EXPECT_FALSE(picture.tag.has_value());
  const MenuRowLayout& speed = RowNamed(*automatic.menu, "Speed");
  ASSERT_TRUE(speed.value.has_value());
  EXPECT_EQ(speed.value->text, "Normal");
  const AccessibilityTree tree =
      BuildAccessibilityTree({.view_model = snapshot_.get(),
                              .layout = &automatic,
                              .catalogue = &catalogue_});
  const auto spoken = std::ranges::find(tree.nodes, std::string("Quality"),
                                        &AccessibleNode::name);
  ASSERT_NE(spoken, tree.nodes.end());
  EXPECT_EQ(spoken->value_text, "Auto, 2160p HDR");
  const Layout manual =
      Compute([](umbra::ui::Harness& harness) { VideoMenu(harness, "v1"); },
              Size{960, 540});
  const MenuRowLayout& chosen = RowNamed(*manual.menu, "Quality");
  EXPECT_EQ(chosen.value->text, "1080p");
  EXPECT_FALSE(chosen.tag.has_value());
  EXPECT_EQ(RowNamed(*manual.menu, "Picture").value->text, "Auto, SDR");
}

TEST_F(LayoutTest, TheQualityPageHasTagsAndTheResolutionThatPlays) {
  settings_menu_ = "panel";
  for (const bool mirrored : {false, true}) {
    const Layout layout = Compute(
        [](umbra::ui::Harness& harness) {
          VideoMenu(harness, "");
          harness.Send(umbra::ui::MenuPick{.index = 0});
        },
        Size{960, 540}, {},
        mirrored ? Locale::kPseudoMirrored : Locale::kEnglish);
    ASSERT_TRUE(layout.menu.has_value());
    const auto named = [&](const std::string& label) -> const MenuRowLayout& {
      return RowNamed(*layout.menu, mirrored ? "[" + label + "]" : label);
    };
    const MenuRowLayout& automatic = named("Auto");
    ASSERT_TRUE(automatic.value.has_value());
    EXPECT_EQ(automatic.value->text, "2160p");
    EXPECT_FALSE(automatic.tag.has_value());
    EXPECT_FALSE(named("720p").tag.has_value());
    for (const auto& [label, tag] :
         {std::pair{"2160p", "4K"}, std::pair{"1080p", "HD"}}) {
      const MenuRowLayout& row = named(label);
      ASSERT_TRUE(row.tag.has_value());
      EXPECT_EQ(row.tag->text.text, tag);
      const float width = row.label.shaped.advance * row.label.font_size;
      const float gap = mirrored ? row.label.origin.x - row.tag->box.Right()
                                 : row.tag->box.x - row.label.origin.x - width;
      EXPECT_NEAR(gap, 10, 0.01F);
      EXPECT_NEAR(row.tag->box.Centre().y, row.hit.Centre().y, 0.01F);
    }
  }
}

TEST_F(LayoutTest, TelevisionQualityPillsAndSegmentsUseTheirOwnSelectedFill) {
  style_.text_primary = Rgba{1, 1, 1, 1};
  MenuLayout menu;
  menu.panel = Rect{0, 0, 286, 120};
  menu.look.emplace().television = true;
  MenuRowLayout& row = menu.rows.emplace_back();
  row.hit = Rect{16, 32, 66, 30};
  row.selected = true;

  for (const auto& [shape, selected_alpha] :
       {std::pair{MenuRowShape::kPill, 0.26F},
        std::pair{MenuRowShape::kSegment, 0.30F}}) {
    row.shape = shape;
    for (const bool highlighted : {false, true}) {
      row.highlighted = highlighted;
      DrawList list;
      PaintMenu(list, menu, style_, Interaction{}, 1);
      const auto fill = std::ranges::find_if(
          list.Commands(), [&](const DrawCommand& command) {
            const auto* box = std::get_if<RoundedRectCommand>(&command);
            return box != nullptr && box->rect == row.hit;
          });
      ASSERT_NE(fill, list.Commands().end());
      EXPECT_EQ(std::get<RoundedRectCommand>(*fill).fill,
                (Rgba{1, 1, 1, highlighted ? 1.0F : selected_alpha}));
    }
  }
}

TEST_F(LayoutTest, TheSettingsPanelFollowsTheSizeOfThePlayer) {
  settings_menu_ = "panel";
  const Layout compact = Compute(MenuInQuality, Size{560, 315});
  ASSERT_TRUE(compact.menu.has_value());
  EXPECT_FLOAT_EQ(compact.menu->panel.Right(), 544);
  EXPECT_FLOAT_EQ(compact.menu->panel.Bottom(), 305);
  EXPECT_GE(compact.menu->panel.y, 10.0F);
  ASSERT_TRUE(compact.menu->close.has_value());
  ASSERT_TRUE(compact.menu->close->icon.has_value());
  EXPECT_FLOAT_EQ(compact.menu->close->icon->Right(), 528);
  EXPECT_FLOAT_EQ(compact.menu->close->hit.width, 46);
  EXPECT_FLOAT_EQ(compact.menu->close->hit.height, 46);
  EXPECT_LE(compact.menu->rows[0].hit.Right(), compact.menu->close->hit.x);
  const Layout small = Compute(MenuOpen, Size{400, 225});
  ASSERT_TRUE(small.menu.has_value());
  EXPECT_TRUE(small.menu->full_player);
  EXPECT_EQ(small.menu->panel, (Rect{0, 0, 400, 225}));
  EXPECT_TRUE(small.menu->title.has_value());
  const Layout portrait = Compute(MenuOpen, Size{330, 587});
  ASSERT_TRUE(portrait.menu.has_value());
  EXPECT_FALSE(portrait.menu->full_player);
  EXPECT_FALSE(portrait.menu->close.has_value());
  EXPECT_FLOAT_EQ(portrait.menu->panel.x, 8);
  EXPECT_FLOAT_EQ(portrait.menu->panel.width, 314);
  EXPECT_FLOAT_EQ(portrait.menu->panel.Bottom(), 579);
  EXPECT_FLOAT_EQ(portrait.menu->look->corner, 20);
  EXPECT_TRUE(portrait.MenuCoversChrome());
  EXPECT_TRUE(small.MenuCoversChrome());
}

void TouchMenuOpen(umbra::ui::Harness& harness) {
  MenuOpen(harness);
  harness.Send(umbra::ui::UseInput{.kind = umbra::ui::InputKind::kTouch});
}

void TouchMenuInQuality(umbra::ui::Harness& harness) {
  TouchMenuOpen(harness);
  harness.Send(umbra::ui::MenuPick{.index = 1});
}

TEST_F(LayoutTest, ACompactTouchPanelLeavesTwentyPixelsOfPicture) {
  settings_menu_ = "panel";
  volume_touch_ = true;
  for (const float width : {339.0F, 400.0F, 479.0F}) {
    for (const auto open : {TouchMenuOpen, TouchMenuInQuality}) {
      const Layout layout = Compute(open, Size{width, 225});
      ASSERT_TRUE(layout.menu.has_value());
      ASSERT_TRUE(layout.menu->look.has_value());
      EXPECT_TRUE(layout.MenuCoversChrome());
      EXPECT_EQ(layout.menu->panel, (Rect{0, 0, width, 205}));
      EXPECT_FLOAT_EQ(layout.menu->look->corner, width < 340 ? 10 : 12);
      ASSERT_FALSE(layout.menu->rows.empty());
      EXPECT_LE(layout.menu->rows.back().hit.Bottom(), 205);
    }
  }
  const Layout inset = Compute(TouchMenuInQuality, Size{480, 270});
  ASSERT_TRUE(inset.menu.has_value());
  EXPECT_FALSE(inset.menu->full_player);
  EXPECT_FLOAT_EQ(inset.menu->panel.x, 178);
  EXPECT_FLOAT_EQ(inset.menu->panel.width, 286);
  EXPECT_FLOAT_EQ(inset.menu->panel.Bottom(), 260);
}

TEST_F(LayoutTest, TheCompactMousePanelRoundsAndFadesItsFillAsOneSurface) {
  settings_menu_ = "panel";
  style_.overlay = Rgba{14.0F / 255, 17.0F / 255, 30.0F / 255, 0.95F};
  for (const auto& [width, corner] :
       {std::pair{339.0F, 10.0F}, std::pair{400.0F, 12.0F},
        std::pair{479.0F, 12.0F}, std::pair{480.0F, 16.0F}}) {
    const Layout layout = Compute(MenuInQuality, Size{width, 225});
    ASSERT_TRUE(layout.menu);
    ASSERT_TRUE(layout.menu->look);
    EXPECT_FLOAT_EQ(layout.menu->look->corner, corner);
    DrawList list;
    PaintMenu(list, *layout.menu, style_, Interaction{}, 0.5F);
    std::size_t fills = 0;
    for (const DrawCommand& command : list.Commands()) {
      const auto* box = std::get_if<RoundedRectCommand>(&command);
      if (box == nullptr || box->rect != layout.menu->panel) {
        continue;
      }
      ++fills;
      EXPECT_FLOAT_EQ(box->radius, corner);
      EXPECT_FLOAT_EQ(box->fill.red, style_.overlay.red);
      EXPECT_FLOAT_EQ(box->fill.green, style_.overlay.green);
      EXPECT_FLOAT_EQ(box->fill.blue, style_.overlay.blue);
      EXPECT_NEAR(box->fill.alpha, width < 480 ? 0.485F : 0.475F, 0.00003F);
    }
    EXPECT_EQ(fills, 1U);
  }
}

TEST_F(LayoutTest, ATouchSettingsPanelCoversChromeAtTabletWidths) {
  settings_menu_ = "panel";
  for (const float width : {620.0F, 799.0F}) {
    const Size viewport{width, width * 9.0F / 16.0F};
    volume_touch_ = true;
    const Layout touch = Compute(TouchMenuInQuality, viewport);
    ASSERT_TRUE(touch.menu.has_value());
    EXPECT_EQ(touch.viewport_controls, umbra::ui::ViewportControls::kWide);
    EXPECT_TRUE(touch.MenuCoversChrome());
    EXPECT_FLOAT_EQ(touch.menu->panel.Bottom(), viewport.height - 10.0F);
    EXPECT_GE(touch.menu->panel.y, 10.0F);
    volume_touch_ = false;
    const Layout mouse = Compute(MenuInQuality, viewport);
    ASSERT_TRUE(mouse.menu.has_value());
    EXPECT_FALSE(mouse.MenuCoversChrome());
    EXPECT_FLOAT_EQ(mouse.menu->panel.Bottom(), viewport.height - 72.0F);
  }
  volume_touch_ = true;
  const Layout beyond_tablet = Compute(TouchMenuInQuality, Size{800, 450});
  ASSERT_TRUE(beyond_tablet.menu.has_value());
  EXPECT_FALSE(beyond_tablet.MenuCoversChrome());
}

TEST_F(LayoutTest, AThemeCanChooseTouchMenuCoverageAndInset) {
  configure_ = [](umbra::ui::UiConfig& config) {
    config.touch_menu_cover_below_px = 750;
    config.touch_menu_inset_px = 16;
  };
  volume_touch_ = true;
  for (const char* style : {"panel", "sheet"}) {
    settings_menu_ = style;
    const Layout wide = Compute(TouchMenuInQuality, Size{749, 420});
    ASSERT_TRUE(wide.menu);
    EXPECT_TRUE(wide.MenuCoversChrome());
    EXPECT_FLOAT_EQ(wide.menu->panel.Bottom(), 404);
    EXPECT_GE(wide.menu->panel.y, 16);
    const Layout outside = Compute(TouchMenuInQuality, Size{750, 420});
    ASSERT_TRUE(outside.menu);
    EXPECT_FALSE(outside.MenuCoversChrome());
    const Layout compact = Compute(TouchMenuInQuality, Size{400, 225});
    ASSERT_TRUE(compact.menu);
    EXPECT_EQ(compact.menu->panel, (Rect{0, 0, 400, 193}));
  }
}

TEST_F(LayoutTest, TheSettingsPanelKeepsTheHighlightedRowInAShortPlayer) {
  settings_menu_ = "panel";
  for (const float height : {135.0F, 160.0F, 225.0F}) {
    const Layout layout = Compute(MenuInQuality, Size{400, height});
    ASSERT_TRUE(layout.menu.has_value());
    const auto current =
        std::ranges::find(layout.menu->rows, true, &MenuRowLayout::highlighted);
    ASSERT_NE(current, layout.menu->rows.end());
    EXPECT_LE(current->hit.Bottom(), layout.menu->panel.Bottom());
    EXPECT_FLOAT_EQ(current->hit.height, 29);
    if (layout.menu->more_below) {
      EXPECT_LE(layout.menu->rows.back().hit.Bottom(),
                layout.menu->panel.Bottom());
      EXPECT_FLOAT_EQ(layout.menu->panel.Bottom(), height);
    }
  }
}

TEST_F(LayoutTest, AShortSettingsPanelEndsWithItsLastRow) {
  settings_menu_ = "panel";
  const auto last_choice = [](umbra::ui::Harness& harness) {
    MenuInQuality(harness);
    harness.Send(umbra::ui::MenuNavigate{umbra::ui::Direction::kUp});
  };
  for (const Size viewport : {Size{400, 145}, Size{640, 200}}) {
    const Layout layout = Compute(last_choice, viewport);
    ASSERT_TRUE(layout.menu.has_value());
    const MenuLayout& menu = *layout.menu;
    EXPECT_FALSE(menu.more_below);
    ASSERT_GE(menu.rows.size(), 3U);
    EXPECT_TRUE(menu.rows.back().highlighted);
    EXPECT_FLOAT_EQ(menu.rows.back().hit.Bottom(), menu.panel.Bottom() - 6);
    EXPECT_FLOAT_EQ(menu.rows[1].hit.y, menu.rows[0].hit.Bottom());
    EXPECT_LT(menu.rows[1].hit.height, 29);
    EXPECT_FLOAT_EQ(menu.rows[2].hit.y, menu.rows[1].hit.Bottom());
    EXPECT_FLOAT_EQ(menu.look->list_top, menu.rows[0].hit.Bottom());
  }
}

TEST_F(LayoutTest, SettingsPanelFadesOnlyWithMoreThanSixPixelsBelow) {
  settings_menu_ = "panel";
  const Layout tall = Compute(MenuInQuality, Size{400, 225});
  ASSERT_TRUE(tall.menu.has_value());
  ASSERT_FALSE(tall.menu->more_below);
  ASSERT_FALSE(tall.menu->rows.empty());
  const float content_height = tall.menu->rows.back().hit.Bottom() + 6;
  for (const float remaining : {7.0F, 6.0F, 0.0F}) {
    SCOPED_TRACE(remaining);
    const Layout layout =
        Compute(MenuInQuality, Size{400, content_height - remaining});
    ASSERT_TRUE(layout.menu.has_value());
    EXPECT_EQ(layout.menu->more_below, remaining > 6);
    ASSERT_EQ(layout.menu->rows.size(), tall.menu->rows.size());
    EXPECT_EQ(layout.menu->rows.back().label.text,
              tall.menu->rows.back().label.text);
  }
}

TEST_F(LayoutTest, GroupedSettingsPanelUsesTheSameFadeThreshold) {
  settings_menu_ = "panel";
  const auto open = [](umbra::ui::Harness& harness) {
    testing::Playing(harness);
    harness.Send(umbra::ui::SetMenu{
        .root = umbra::ui::BuildPlayerMenu(
            VideoTracks(), "", {}, false, true, true,
            {.detailed = true, .panel = true, .quality_bars = true})});
    harness.Send(umbra::ui::Activate{.id = umbra::ui::ControlId::kSettings});
    harness.Send(umbra::ui::MenuPick{.index = 0});
  };
  const Layout tall = Compute(open, Size{640, 360});
  ASSERT_TRUE(tall.menu.has_value());
  ASSERT_TRUE(
      std::ranges::any_of(tall.menu->rows, [](const MenuRowLayout& row) {
        return row.shape == MenuRowShape::kBar;
      }));
  constexpr float top_inset = 12;
  const float fitting_height = 360 - tall.menu->panel.y + top_inset;
  for (const float remaining : {7.0F, 6.0F, 0.0F}) {
    SCOPED_TRACE(remaining);
    const Layout layout = Compute(open, Size{640, fitting_height - remaining});
    ASSERT_TRUE(layout.menu.has_value());
    EXPECT_EQ(layout.menu->more_below, remaining > 6);
  }
}

TEST_F(LayoutTest, TheSettingsPanelHasTallerRowsForTouchAndTelevision) {
  settings_menu_ = "panel";
  volume_touch_ = true;
  const Layout touch = Compute(MenuInQuality, Size{960, 540});
  ASSERT_TRUE(touch.menu.has_value());
  EXPECT_FLOAT_EQ(touch.menu->rows[0].hit.height, 42);
  EXPECT_FLOAT_EQ(touch.menu->rows[1].hit.height, 42);
  volume_touch_ = false;
  configure_ = [](umbra::ui::UiConfig& config) {
    config.layout = umbra::ui::Layout::kTv;
  };
  const Layout television = Compute(MenuInQuality, Size{1920, 1080});
  ASSERT_TRUE(television.menu.has_value());
  EXPECT_FLOAT_EQ(television.menu->rows[0].hit.height, 48);
  EXPECT_FLOAT_EQ(television.menu->rows[1].hit.height, 43.5F);
  EXPECT_FLOAT_EQ(television.menu->panel.width, 429);
}

TEST_F(LayoutTest, TheSettingsPanelShortensTextThatDoesNotFit) {
  settings_menu_ = "panel";
  const auto open = [](umbra::ui::Harness& harness) {
    umbra::ui::TrackCatalogue tracks = MenuTracks();
    tracks.audio[0].label =
        "English with a description of every scene for blind viewers";
    testing::Playing(harness);
    harness.Send(
        umbra::ui::SetMenu{.root = umbra::ui::BuildPlayerMenu(tracks, "")});
    harness.Send(umbra::ui::Activate{.id = umbra::ui::ControlId::kSettings});
  };
  const Layout layout = Compute(open, Size{960, 540});
  ASSERT_TRUE(layout.menu.has_value());
  const MenuRowLayout& row = layout.menu->rows[0];
  ASSERT_TRUE(row.value.has_value());
  const float label_end =
      row.label.origin.x + (row.label.shaped.advance * row.label.font_size);
  EXPECT_GE(row.value->origin.x, label_end + 9.5F);
  EXPECT_LE(
      row.value->origin.x + (row.value->shaped.advance * row.value->font_size),
      row.trailing->box.x);
}

TEST_F(LayoutTest, ASettingsPanelMirrorsForRightToLeftText) {
  settings_menu_ = "panel";
  const Layout layout =
      Compute(MenuOpen, Size{960, 540}, {}, Locale::kPseudoMirrored);
  ASSERT_TRUE(layout.menu.has_value());
  const MenuLayout& menu = *layout.menu;
  EXPECT_FLOAT_EQ(menu.panel.x, 16);
  const MenuRowLayout& row = menu.rows[0];
  EXPECT_EQ(row.trailing->icon, IconId::kBack);
  EXPECT_FLOAT_EQ(row.trailing->box.x, row.hit.x + 10);
  EXPECT_LT(row.value->origin.x, row.label.origin.x);
}

TEST_F(LayoutTest, ASubmenuHasAPinnedBackRowAndMarksTheSelectedChoice) {
  const Layout layout = Compute(MenuInQuality, Size{480, 480});
  ASSERT_TRUE(layout.menu.has_value());
  const MenuLayout& menu = *layout.menu;
  ASSERT_EQ(menu.rows.size(), 5U);
  EXPECT_TRUE(menu.rows[0].header);
  EXPECT_EQ(menu.rows[0].item, -1);
  EXPECT_EQ(menu.rows[0].label.text, "Quality");
  EXPECT_TRUE(menu.rows[1].selected);
  EXPECT_TRUE(menu.rows[1].check.has_value());
  EXPECT_EQ(menu.rows[1].label.text, "Auto");
  EXPECT_FALSE(menu.rows[2].selected);
  EXPECT_FALSE(menu.rows[2].check.has_value());
  EXPECT_EQ(menu.rows[3].label.text, "720p");
  for (std::size_t index = 1; index < menu.rows.size(); ++index) {
    EXPECT_FALSE(menu.rows[index].marker.has_value());
    EXPECT_LT(menu.rows[index - 1].hit.y, menu.rows[index].hit.y);
  }
}

TEST_F(LayoutTest, ALongMenuScrollsAroundTheHighlightedRowInASmallWindow) {
  const Layout layout = Compute(
      [](umbra::ui::Harness& harness) {
        MenuInQuality(harness);
        harness.Send(
            umbra::ui::MenuNavigate{.direction = umbra::ui::Direction::kDown});
        harness.Send(
            umbra::ui::MenuNavigate{.direction = umbra::ui::Direction::kDown});
        harness.Send(
            umbra::ui::MenuNavigate{.direction = umbra::ui::Direction::kDown});
      },
      Size{620, 330});
  ASSERT_TRUE(layout.menu.has_value());
  const MenuLayout& menu = *layout.menu;
  EXPECT_GE(menu.panel.y, 0.0F);
  EXPECT_LE(menu.panel.Bottom(), layout.band.y);
  EXPECT_TRUE(menu.rows.front().header);
  const auto highlighted = std::ranges::find_if(
      menu.rows, [](const MenuRowLayout& row) { return row.highlighted; });
  ASSERT_NE(highlighted, menu.rows.end());
  EXPECT_EQ(highlighted->item, 3);
  EXPECT_LT(menu.rows.size(), 5U);
}

TEST_F(LayoutTest, TheMenuPanelStaysInsideAVeryNarrowWindow) {
  const Layout layout = Compute(MenuOpen, Size{160, 270});
  ASSERT_TRUE(layout.menu.has_value());
  EXPECT_GE(layout.menu->panel.x, 0.0F);
  EXPECT_LE(layout.menu->panel.Right(), 160.0F);
}

TEST_F(LayoutTest, SettingsKeepTheirPageAndHighlightWhenThePlayerResizes) {
  using umbra::ui::ControlId;
  const Layout wide = Compute(MenuInQuality, Size{480, 271});
  ASSERT_TRUE(wide.menu);
  EXPECT_FALSE(wide.menu->full_player);
  EXPECT_TRUE(wide.MenuCoversChrome());
  EXPECT_FLOAT_EQ(wide.menu->panel.width, 286);
  EXPECT_FLOAT_EQ(wide.menu->panel.Bottom(), 261);
  const auto highlighted = snapshot_->menu.highlighted;
  const auto path = snapshot_->menu.path;
  for (const Size viewport :
       {Size{479, 271}, Size{339, 192}, Size{239, 136}, Size{620, 350}}) {
    umbra::ui::UiConfig config = harness_->Machine().Config();
    config.viewport_controls = ViewportControlsFor(viewport, false);
    harness_->SetConfig(config);
    snapshot_ = harness_->Snapshot();
    const Layout layout = Relayout(viewport);
    ASSERT_TRUE(layout.menu);
    EXPECT_EQ(snapshot_->menu.path, path);
    EXPECT_EQ(snapshot_->menu.highlighted, highlighted);
    const auto current =
        std::ranges::find(layout.menu->rows, true, &MenuRowLayout::highlighted);
    ASSERT_NE(current, layout.menu->rows.end());
    EXPECT_EQ(current->item, static_cast<std::int32_t>(highlighted));
    EXPECT_EQ(layout.menu->full_player, viewport.width < 480);
    if (layout.menu->full_player) {
      EXPECT_EQ(layout.menu->panel,
                Rect(0, 0, viewport.width, viewport.height));
      ASSERT_TRUE(layout.menu->close);
      EXPECT_TRUE(layout.menu->close->hit.Intersected(current->hit).Empty());
    }
    const auto* seek = umbra::ui::FindControl(snapshot_->controls.controls,
                                              ControlId::kSeekBar);
    ASSERT_NE(seek, nullptr);
    EXPECT_EQ(seek->focusable, viewport.width >= 240);
  }
}

TEST_F(LayoutTest, ControlsAndMenusFitFrom200To700LogicalPixels) {
  for (const Locale locale :
       {Locale::kEnglish, Locale::kSpanish, Locale::kCatalan,
        Locale::kPseudoAccented, Locale::kPseudoMirrored}) {
    static_cast<void>(Compute(MenuInQuality, Size{700, 395}, {}, locale));
    for (int pixels = 200; pixels <= 700; ++pixels) {
      SCOPED_TRACE(pixels);
      const auto width = static_cast<float>(pixels);
      const float height = std::ceil(width * 9 / 16) + 1;
      const Layout layout = Relayout(Size{width, height});
      for (const ControlLayout& control : layout.controls) {
        EXPECT_GE(control.hit.x, 0.0F);
        EXPECT_GE(control.hit.y, 0.0F);
        EXPECT_LE(control.hit.Right(), width + 0.001F);
        EXPECT_LE(control.hit.Bottom(), height + 0.001F);
        EXPECT_GE(control.hit.width, style_.target);
        EXPECT_GE(control.hit.height, style_.target);
        for (const ControlLayout& other : layout.controls) {
          if (&control != &other) {
            EXPECT_TRUE(control.hit.Intersected(other.hit).Empty());
          }
        }
      }
      ASSERT_TRUE(layout.menu);
      const Rect viewport{0, 0, width, height};
      EXPECT_EQ(layout.menu->panel.Intersected(viewport), layout.menu->panel);
      for (const MenuRowLayout& row : layout.menu->rows) {
        EXPECT_EQ(row.hit.Intersected(layout.menu->panel), row.hit);
        EXPECT_GE(row.hit.height, style_.target);
      }
    }
  }
}

TEST_F(LayoutTest, MenuTextFitsItsRowInEveryLanguageAtEveryWidth) {
  for (const Locale locale :
       {Locale::kEnglish, Locale::kSpanish, Locale::kCatalan, Locale::kRussian,
        Locale::kPseudoAccented, Locale::kPseudoMirrored}) {
    static_cast<void>(Compute(MenuInQuality, Size{700, 395}, {}, locale));
    for (int pixels = 200; pixels <= 700; ++pixels) {
      SCOPED_TRACE(pixels);
      const auto width = static_cast<float>(pixels);
      const Layout layout =
          Relayout(Size{width, std::ceil(width * 9 / 16) + 1});
      ASSERT_TRUE(layout.menu);
      for (const MenuRowLayout& row : layout.menu->rows) {
        const auto right = [](const TextBlock& block) {
          return block.origin.x + (block.shaped.advance * block.font_size);
        };
        EXPECT_GE(row.label.origin.x, row.hit.x - 0.5F);
        EXPECT_LE(right(row.label), row.hit.Right() + 0.5F);
        if (row.value.has_value()) {
          EXPECT_TRUE(right(row.label) <= row.value->origin.x + 0.5F ||
                      right(*row.value) <= row.label.origin.x + 0.5F)
              << row.label.text << " " << row.value->text;
        }
      }
    }
  }
}

TEST_F(LayoutTest, ALabelTooLongForItsRowIsShortenedOnlyWhereItIsDrawn) {
  const Layout wide = Compute(MenuOpen, Size{700, 395});
  const Layout narrow = Compute(MenuOpen, Size{100, 57});
  ASSERT_TRUE(wide.menu.has_value());
  ASSERT_TRUE(narrow.menu.has_value());
  const MenuRowLayout& full = wide.menu->rows[0];
  const MenuRowLayout& cut = narrow.menu->rows[0];
  EXPECT_EQ(cut.label.text, full.label.text);
  EXPECT_LT(cut.label.shaped.advance, full.label.shaped.advance);
  EXPECT_FALSE(cut.label.shaped.glyphs.empty());
}

TEST_F(LayoutTest, TheMirroredMenuStartsAtTheRightEdgeOfEachRow) {
  const Layout ltr = Compute(MenuOpen, Size{480, 270});
  const Layout rtl =
      Compute(MenuOpen, Size{480, 270}, {}, Locale::kPseudoMirrored);
  ASSERT_TRUE(ltr.menu.has_value());
  ASSERT_TRUE(rtl.menu.has_value());
  const MenuRowLayout& row = rtl.menu->rows[0];
  EXPECT_GT(row.label.origin.x,
            rtl.menu->panel.Centre().x - row.label.shaped.advance);
  EXPECT_LT(rtl.menu->rows[0].marker->origin.x, row.label.origin.x);
  EXPECT_GT(ltr.menu->rows[0].marker->origin.x,
            ltr.menu->rows[0].label.origin.x);
}

TEST_F(LayoutTest, NoMenuIsPlacedDuringAnAdBreak) {
  const Layout layout = Compute(
      [](umbra::ui::Harness& harness) {
        MenuOpen(harness);
        harness.Send(umbra::ui::AdBreakStarted{});
      },
      Size{480, 270});
  EXPECT_FALSE(layout.menu.has_value());
}

void PlayingWithHiddenControls(umbra::ui::Harness& harness) {
  testing::Playing(harness);
  harness.Send(umbra::ui::Intent{umbra::ui::HideControls{}});
}

class ProgressTrackTest : public ComposeTest {
 protected:
  struct TrackParts {
    bool track = false;
    bool buffered = false;
    bool played = false;
    bool knob = false;
    friend bool operator==(const TrackParts&, const TrackParts&) = default;
  };

  void Configure(umbra::ui::ProgressRest rest, umbra::ui::ProgressKnob knob,
                 umbra::ui::ProgressWake wake, umbra::ui::IdleMode idle) {
    configure_ = [=](umbra::ui::UiConfig& config) {
      config.progress_rest = rest;
      config.progress_knob = knob;
      config.progress_wake = wake;
      config.controls_idle = idle;
    };
  }

  [[nodiscard]] FrameInput InputFor(const umbra::ui::ViewModel& model) {
    FrameInput input;
    input.view_model = &model;
    input.layout = &layout_;
    input.style = &style_;
    input.shaper = &Shaper();
    input.catalogue = &catalogue_;
    input.chrome_alpha = 1;
    input.viewport = layout_.viewport;
    return input;
  }

  [[nodiscard]] TrackParts Parts(const DrawList& list) const {
    TrackParts parts;
    const ControlLayout* seek = layout_.Find(umbra::ui::ControlId::kSeekBar);
    if (seek == nullptr) {
      return parts;
    }
    for (const DrawCommand& command : list.Commands()) {
      const auto* box = std::get_if<RoundedRectCommand>(&command);
      if (box == nullptr) {
        continue;
      }
      const bool on_track = box->rect.y == seek->track.y &&
                            box->rect.height == seek->track.height;
      parts.track |= on_track && box->fill == style_.track;
      parts.buffered |= on_track && box->fill == style_.buffered;
      parts.played |= on_track && box->fill == style_.played;
      parts.knob |= box->rect.width == style_.medium &&
                    box->rect.height == style_.medium &&
                    box->rect.Centre().y == seek->track.Centre().y &&
                    box->fill == style_.accent;
    }
    return parts;
  }
};

TEST(VolumeLineInputTest, PressPublishesTheLandingBeforeThePlayerReportsIt) {
  testing::DriverHarness harness;
  testing::Start(harness);
  Layout layout;
  layout.viewport = Size{480, 270};
  ControlLayout volume;
  volume.id = umbra::ui::ControlId::kVolume;
  volume.slider = true;
  volume.track = Rect{100, 100, 100, 4};
  volume.hit = volume.track.Inflated(10);
  layout.controls.push_back(volume);
  InputTranslator translator;
  LineMotion line;
  const auto draw = [&](std::int64_t now_us) {
    const auto snapshot = harness.Driver().TakeSnapshot();
    const auto* view = umbra::ui::FindControl(snapshot->controls.controls,
                                              umbra::ui::ControlId::kVolume);
    EXPECT_NE(view, nullptr);
    const double level = view == nullptr ? 0 : view->value_now;
    return line.Update(LineSample{.target = level,
                                  .value = level,
                                  .rate_per_us = 0,
                                  .tolerance = 0.001,
                                  .fraction_per_unit = 1,
                                  .pointer = std::nullopt,
                                  .held = translator.VolumeDragging(),
                                  .still = false},
                       now_us);
  };
  EXPECT_NEAR(draw(0).dot, 0.7, 0.0001);
  SDL_Event press{};
  press.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  press.button.button = SDL_BUTTON_LEFT;
  press.button.which = 1;
  press.button.x = 180;
  press.button.y = 102;
  for (const auto& input : translator.Translate(press, layout, true)) {
    harness.Send(input);
  }
  ASSERT_TRUE(translator.VolumeDragging());
  EXPECT_NEAR(draw(1000).dot, 0.7, 0.0001);
  EXPECT_NEAR(draw(1000 + (kLineGlideUs / 2)).dot, 0.7875, 0.0001);
  EXPECT_NE(std::ranges::find(harness.Player().calls, "volume:0.800000"),
            harness.Player().calls.end());
  SDL_Event move{};
  move.type = SDL_EVENT_MOUSE_MOTION;
  move.motion.which = 1;
  move.motion.state = SDL_BUTTON_LMASK;
  move.motion.x = 120;
  move.motion.y = 102;
  for (const auto& input : translator.Translate(move, layout, true)) {
    harness.Send(input);
  }
  EXPECT_NEAR(draw(1001 + (kLineGlideUs / 2)).dot, 0.2, 0.0001);
  EXPECT_NE(std::ranges::find(harness.Player().calls, "volume:0.200000"),
            harness.Player().calls.end());
}

Point VolumeLinePoint(const ControlLayout& control, float fraction) {
  return control.vertical ? Point{102, 200 - (100 * fraction)}
                          : Point{control.rtl ? 200 - (100 * fraction)
                                              : 100 + (100 * fraction),
                                  102};
}

float VolumeLineWidth(const DrawList& list, const Style& style,
                      const ControlLayout& control, float opacity) {
  for (const DrawCommand& command : list.Commands()) {
    const auto* box = std::get_if<RoundedRectCommand>(&command);
    if (box != nullptr && box->fill.red == style.played.red &&
        box->fill.green == style.played.green &&
        box->fill.blue == style.played.blue &&
        std::abs(box->fill.alpha - (style.played.alpha * opacity)) < 0.0001F &&
        (control.vertical ? box->rect.width == 4 : box->rect.height == 4)) {
      return control.vertical ? box->rect.height : box->rect.width;
    }
  }
  return 0.0F;
}

std::optional<Point> VolumeLineKnob(const DrawList& list, const Style& style,
                                    const ControlLayout& control) {
  for (const DrawCommand& command : list.Commands()) {
    const auto* box = std::get_if<RoundedRectCommand>(&command);
    if (box != nullptr && box->fill == style.played && box->rect.width == 14 &&
        box->rect.height == 14 &&
        (control.vertical ? box->rect.Centre().x == 102
                          : box->rect.Centre().y == 102)) {
      return box->rect.Centre();
    }
  }
  return std::nullopt;
}

TEST_F(ComposeTest, VolumeLinePointsAndGlidesInBothDirections) {
  using umbra::ui::ControlId;
  for (const int direction : {0, 1, 2}) {
    SCOPED_TRACE(direction);
    static_cast<void>(Compute(testing::Playing, Size{480, 270}));
    umbra::ui::ViewModel model = *snapshot_;
    auto volume = std::ranges::find_if(
        model.controls.controls,
        [](const auto& control) { return control.id == ControlId::kVolume; });
    ASSERT_NE(volume, model.controls.controls.end());
    volume->value_min = 0;
    volume->value_max = 1;
    volume->value_now = 0.4;
    Layout layout;
    layout.viewport = Size{480, 270};
    ControlLayout control;
    control.id = ControlId::kVolume;
    control.slider = true;
    control.vertical = direction == 2;
    control.rtl = direction == 1;
    control.track =
        control.vertical ? Rect{100, 100, 4, 100} : Rect{100, 100, 100, 4};
    control.hit = control.track.Inflated(10);
    control.knob_diameter = 14;
    layout.controls.push_back(control);
    ThemedChromeMotion motion;
    FrameInput input;
    input.view_model = &model;
    input.layout = &layout;
    input.style = &style_;
    input.shaper = &Shaper();
    input.catalogue = &catalogue_;
    input.viewport = layout.viewport;
    input.chrome_alpha = 1;
    input.chrome_motion = &motion;
    static_cast<void>(Compose(input));
    input.interaction.pointer = VolumeLinePoint(control, 0.8F);
    input.now_us = 1000;
    static_cast<void>(Compose(input));
    EXPECT_TRUE(motion.Active());
    input.now_us += kLineGlideUs / 2;
    DrawList drawing = Compose(input);
    EXPECT_NEAR(VolumeLineWidth(drawing, style_, control, 0.5F), 75, 0.01F);
    EXPECT_NEAR(VolumeLineWidth(drawing, style_, control, 1), 40, 0.01F);
    input.now_us += kLineGlideUs / 2;
    drawing = Compose(input);
    EXPECT_NEAR(VolumeLineWidth(drawing, style_, control, 0.5F), 80, 0.01F);
    EXPECT_FALSE(motion.volume_line.Active());
    input.interaction.pointer = VolumeLinePoint(control, 0.2F);
    drawing = Compose(input);
    EXPECT_NEAR(VolumeLineWidth(drawing, style_, control, 0.5F), 40, 0.01F);
    EXPECT_NEAR(VolumeLineWidth(drawing, style_, control, 1), 20, 0.01F);
    const std::optional<Point> first_knob =
        VolumeLineKnob(drawing, style_, control);
    ASSERT_TRUE(first_knob.has_value());
    EXPECT_NEAR(first_knob->x, VolumeLinePoint(control, 0.4F).x, 0.01F);
    EXPECT_NEAR(first_knob->y, VolumeLinePoint(control, 0.4F).y, 0.01F);
    input.interaction.pointer.reset();
    static_cast<void>(Compose(input));
    input.now_us += kLineGlideUs;
    EXPECT_FLOAT_EQ(VolumeLineWidth(Compose(input), style_, control, 0.5F), 0);
    volume->value_now = 0.8;
    drawing = Compose(input);
    EXPECT_NEAR(VolumeLineWidth(drawing, style_, control, 1), 40, 0.01F);
    input.now_us += kLineGlideUs / 2;
    drawing = Compose(input);
    EXPECT_NEAR(VolumeLineWidth(drawing, style_, control, 1), 75, 0.01F);
    const std::optional<Point> second_knob =
        VolumeLineKnob(drawing, style_, control);
    ASSERT_TRUE(second_knob.has_value());
    EXPECT_NEAR(second_knob->x, VolumeLinePoint(control, 0.75F).x, 0.01F);
    EXPECT_NEAR(second_knob->y, VolumeLinePoint(control, 0.75F).y, 0.01F);
    volume->value_now = 1;
    EXPECT_NEAR(VolumeLineWidth(Compose(input), style_, control, 1), 75, 0.01F);
    input.now_us += kLineGlideUs;
    EXPECT_NEAR(VolumeLineWidth(Compose(input), style_, control, 1), 100,
                0.01F);
    EXPECT_FALSE(motion.volume_line.Active());
  }
}

TEST_F(ComposeTest, VolumeSoftIsSuppressedAndReducedMotionSkipsGlides) {
  using umbra::ui::ControlId;
  volume_open_ = true;
  const Layout layout = Compute(testing::FocusedVolume, Size{960, 540});
  const ControlLayout* control = layout.Find(ControlId::kVolume);
  ASSERT_NE(control, nullptr);
  umbra::ui::ViewModel model = *snapshot_;
  ThemedChromeMotion motion;
  FrameInput input;
  input.view_model = &model;
  input.layout = &layout;
  input.style = &style_;
  input.shaper = &Shaper();
  input.catalogue = &catalogue_;
  input.viewport = layout.viewport;
  input.chrome_alpha = 1;
  input.chrome_motion = &motion;
  input.interaction.pointer = control->track.Centre();
  const auto soft = [&] {
    Rgba colour = style_.played;
    colour.alpha *= kLineSoftOpacity;
    return Fills(Compose(input), colour);
  };
  EXPECT_GT(soft(), 0U);
  input.volume_touch = true;
  EXPECT_EQ(soft(), 0U);
  input.volume_touch = false;
  model.modes.layout = umbra::ui::Layout::kTv;
  EXPECT_EQ(soft(), 0U);
  model.modes.layout = umbra::ui::Layout::kDesktop;
  model.modes.ad_active = true;
  EXPECT_EQ(soft(), 0U);
  auto volume = std::ranges::find_if(
      model.controls.controls,
      [](const auto& item) { return item.id == ControlId::kVolume; });
  ASSERT_NE(volume, model.controls.controls.end());
  volume->value_now = 0.3;
  static_cast<void>(Compose(input));
  EXPECT_FALSE(motion.volume_line.Active());
  model.modes.ad_active = false;
  input.volume_held = true;
  EXPECT_EQ(soft(), 0U);
  input.volume_held = false;
  input.reduced_motion = true;
  volume->value_now = 0.1;
  static_cast<void>(Compose(input));
  EXPECT_FALSE(motion.volume_line.Active());
}

TEST_F(ProgressTrackTest, AdDotsSitInGapsUntilTheirBreakHasPassed) {
  Configure(umbra::ui::ProgressRest::kLine, umbra::ui::ProgressKnob::kAwake,
            umbra::ui::ProgressWake::kHover, umbra::ui::IdleMode::kProgress);
  layout_ = Compute(testing::Playing, Size{960, 540});
  const auto* seek = layout_.Find(umbra::ui::ControlId::kSeekBar);
  ASSERT_NE(seek, nullptr);
  umbra::ui::ViewModel model = *snapshot_;
  model.progress.style = umbra::ui::ProgressStyle{.rest_height_px = 4,
                                                  .awake_height_px = 8,
                                                  .rest_opacity = 0.22,
                                                  .near_opacity = 0.22,
                                                  .show_buffered = false};
  model.progress.ad_marks = umbra::ui::AdMarks::kDot;
  const auto end = model.seek_bar.duration_us;
  ASSERT_GT(end, 0);
  const auto ad = [end](double at, bool played) {
    umbra::ui::AdTimelineMarker marker;
    marker.start_us = static_cast<std::int64_t>(static_cast<double>(end) * at);
    marker.style = umbra::ui::AdMarkerStyle::kHighlight;
    marker.played = played;
    return marker;
  };
  model.seek_bar.ad_markers = {ad(0.75, false), ad(0.9, true), ad(0, false)};
  model.seek_bar.scrub =
      umbra::ui::ScrubPreview{.fraction = 0.5, .position_us = end / 2};
  FrameInput input;
  input.view_model = &model;
  input.layout = &layout_;
  input.style = &style_;
  input.shaper = &Shaper();
  input.catalogue = &catalogue_;
  input.chrome_alpha = 1;
  input.viewport = layout_.viewport;
  const auto dots = [&] {
    std::vector<Rect> found;
    for (const DrawCommand& command : Compose(input).Commands()) {
      if (const auto* box = std::get_if<RoundedRectCommand>(&command);
          box != nullptr && box->fill == kAdDotColour) {
        found.push_back(box->rect);
      }
    }
    return found;
  };
  const auto cut_bars = [&] {
    const DrawList list = Compose(input);
    return std::ranges::count_if(
        list.Commands(), [](const DrawCommand& command) {
          return std::holds_alternative<CutBarCommand>(command);
        });
  };
  const auto shown = dots();
  ASSERT_EQ(shown.size(), 1U);
  EXPECT_FLOAT_EQ(shown.front().width, 9);
  EXPECT_NEAR(shown.front().Centre().x,
              seek->track.x + (seek->track.width * 0.75F), 0.01F);
  EXPECT_EQ(cut_bars(), 1);
  model.seek_bar.scrub =
      umbra::ui::ScrubPreview{.fraction = 0.8, .position_us = end * 8 / 10};
  EXPECT_TRUE(dots().empty());
  EXPECT_EQ(cut_bars(), 0);
}

TEST_F(ProgressTrackTest, AnUprightThemedWindowKeepsItsKnob) {
  Configure(umbra::ui::ProgressRest::kLine, umbra::ui::ProgressKnob::kAwake,
            umbra::ui::ProgressWake::kHover, umbra::ui::IdleMode::kProgress);
  layout_ = Compute(testing::Playing, Size{480, 800});
  const auto* seek = layout_.Find(umbra::ui::ControlId::kSeekBar);
  ASSERT_NE(seek, nullptr);
  const float centre = seek->track.Centre().y;
  umbra::ui::ViewModel model = *snapshot_;
  model.progress.style = umbra::ui::ProgressStyle{
      .rest_height_px = 4, .awake_height_px = 8, .show_buffered = false};
  const FrameInput input = InputFor(model);
  const auto knob = [&] {
    const DrawList list = Compose(input);
    return std::ranges::any_of(
        list.Commands(), [centre](const DrawCommand& command) {
          const auto* box = std::get_if<RoundedRectCommand>(&command);
          return box != nullptr && box->rect.width > 8 &&
                 box->rect.width == box->rect.height &&
                 std::abs(box->rect.Centre().y - centre) < 0.5F;
        });
  };
  layout_.viewport_controls = umbra::ui::ViewportControls::kCompact;
  EXPECT_FALSE(knob());
  layout_.viewport_controls = umbra::ui::ViewportControls::kUpright;
  EXPECT_TRUE(knob());
  model.modes.chrome_visible = false;
  EXPECT_FALSE(knob());
}

TEST_F(ProgressTrackTest, AnUprightThemedWindowShowsItsTrackWithoutAPointer) {
  Configure(umbra::ui::ProgressRest::kLine, umbra::ui::ProgressKnob::kAwake,
            umbra::ui::ProgressWake::kHover, umbra::ui::IdleMode::kProgress);
  for (const Size viewport : {Size{960, 540}, Size{390, 693}}) {
    SCOPED_TRACE(viewport.width);
    layout_ = Compute(testing::Playing, viewport);
    umbra::ui::ViewModel model = *snapshot_;
    model.progress.style = umbra::ui::ProgressStyle{.rest_height_px = 4,
                                                    .awake_height_px = 8,
                                                    .rest_opacity = 0,
                                                    .near_opacity = 0.2,
                                                    .show_buffered = false};
    const auto* seek = layout_.Find(umbra::ui::ControlId::kSeekBar);
    ASSERT_NE(seek, nullptr);
    const DrawList list = Compose(InputFor(model));
    EXPECT_EQ(std::ranges::any_of(
                  list.Commands(),
                  [&](const DrawCommand& command) {
                    const auto* box = std::get_if<RoundedRectCommand>(&command);
                    return box != nullptr &&
                           box->rect.Centre().y == seek->track.Centre().y &&
                           box->rect.width == seek->track.width &&
                           std::abs(box->fill.alpha - 0.2F) < 0.001F;
                  }),
              viewport.height > viewport.width);
  }
}

TEST_F(ProgressTrackTest, ThemedTrackAndShadeAdvanceOnSeparateTimelines) {
  Configure(umbra::ui::ProgressRest::kLine, umbra::ui::ProgressKnob::kAwake,
            umbra::ui::ProgressWake::kHover, umbra::ui::IdleMode::kProgress);
  layout_ = Compute(testing::Playing, Size{480, 270});
  const auto* seek = layout_.Find(umbra::ui::ControlId::kSeekBar);
  ASSERT_NE(seek, nullptr);
  umbra::ui::ViewModel model = *snapshot_;
  model.progress.style = umbra::ui::ProgressStyle{.rest_height_px = 4,
                                                  .awake_height_px = 8,
                                                  .rest_opacity = 0,
                                                  .near_opacity = 0.2,
                                                  .show_buffered = false};
  model.progress.bottom_shade = umbra::ui::BottomShade{.height = 0.42,
                                                       .rest_strength = 0.85,
                                                       .near_strength = 1,
                                                       .smallest_height = 0.6};
  FrameInput input;
  input.view_model = &model;
  input.layout = &layout_;
  input.style = &style_;
  input.shaper = &Shaper();
  input.catalogue = &catalogue_;
  input.chrome_alpha = 1;
  input.viewport = layout_.viewport;
  ThemedChromeMotion motion;
  input.chrome_motion = &motion;
  const auto compose_at = [&](std::int64_t now_us) {
    input.now_us = now_us;
    return Compose(input);
  };
  const auto played_height = [&](const DrawList& list) {
    for (const DrawCommand& command : list.Commands()) {
      if (const auto* box = std::get_if<RoundedRectCommand>(&command);
          box != nullptr && box->fill == style_.played &&
          std::abs(box->rect.Centre().y - seek->track.Centre().y) <= 0.5F) {
        return box->rect.height;
      }
    }
    return 0.0F;
  };
  const auto shade_strength = [](const DrawList& list) {
    if (list.Empty()) {
      return 0.0F;
    }
    const auto* shade = std::get_if<ShadeCommand>(&list.Commands().front());
    return shade == nullptr ? 0.0F : shade->bottom_alpha;
  };
  const DrawList rest = compose_at(0);
  EXPECT_FLOAT_EQ(played_height(rest), 4);
  EXPECT_FLOAT_EQ(shade_strength(rest), 0.68F * 0.85F);
  Rgba rail{1, 1, 1, 0.2F};
  EXPECT_EQ(Fills(rest, rail), 0U);

  const Point track_centre = seek->track.Centre();
  input.interaction.pointer = Point{track_centre.x, track_centre.y + 17};
  static_cast<void>(compose_at(1'000));
  const DrawList near = compose_at(201'000);
  EXPECT_FLOAT_EQ(played_height(near), 4);
  EXPECT_EQ(Fills(near, rail), 1U);
  EXPECT_LT(shade_strength(near), 0.68F);
  EXPECT_TRUE(motion.Active());
  EXPECT_FLOAT_EQ(shade_strength(compose_at(251'000)), 0.68F);

  input.interaction.pointer = seek->track.Centre();
  static_cast<void>(compose_at(252'000));
  const float halfway = played_height(compose_at(332'000));
  EXPECT_GT(halfway, 4);
  EXPECT_LT(halfway, 8);
  const DrawList awake = compose_at(412'000);
  EXPECT_FLOAT_EQ(played_height(awake), 8);
  EXPECT_TRUE(
      std::ranges::any_of(awake.Commands(), [&](const DrawCommand& command) {
        const auto* box = std::get_if<RoundedRectCommand>(&command);
        return box != nullptr && box->fill == style_.played &&
               box->rect.height == 14 && box->rect.width == 14 &&
               box->rect.Centre().y == seek->track.Centre().y;
      }));
  EXPECT_TRUE(motion.Active());
  rail.alpha = 0.3F;
  EXPECT_EQ(Fills(compose_at(452'000), rail), 1U);
  EXPECT_FALSE(motion.Active());

  model.seek_bar.scrub =
      umbra::ui::ScrubPreview{.fraction = 0.8, .position_us = 480'000'000};
  input.interaction.pointer.reset();
  input.touch_input = true;
  input.reduced_motion = true;
  EXPECT_FLOAT_EQ(played_height(compose_at(453'000)), 11);
  EXPECT_FALSE(motion.Active());
  model.progress.knob = umbra::ui::ProgressKnob::kNever;
  const DrawList touch_drag = compose_at(454'000);
  EXPECT_TRUE(std::ranges::any_of(
      touch_drag.Commands(), [&](const DrawCommand& command) {
        const auto* box = std::get_if<RoundedRectCommand>(&command);
        return box != nullptr && box->fill == style_.played &&
               box->rect.height > 11 && box->rect.width == box->rect.height &&
               box->rect.Centre().y == seek->track.Centre().y;
      }));

  model.seek_bar.scrub.reset();
  input.touch_input = false;
  model.modes.layout = umbra::ui::Layout::kTv;
  model.focus.target = umbra::ui::ControlId::kSeekBar;
  const DrawList tv_focus = compose_at(454'001);
  EXPECT_TRUE(
      std::ranges::any_of(tv_focus.Commands(), [&](const DrawCommand& command) {
        const auto* box = std::get_if<RoundedRectCommand>(&command);
        return box != nullptr && box->fill == style_.played &&
               box->rect.height == 31.5F && box->rect.width == 31.5F &&
               box->rect.Centre().y == seek->track.Centre().y;
      }));
  const auto themed_seek = std::ranges::find(
      layout_.controls, umbra::ui::ControlId::kSeekBar, &ControlLayout::id);
  ASSERT_NE(themed_seek, layout_.controls.end());
  themed_seek->region = "edge";
  const DrawList edge_focus = compose_at(454'002);
  EXPECT_TRUE(std::ranges::any_of(
      edge_focus.Commands(), [&](const DrawCommand& command) {
        const auto* cap = std::get_if<PushClipCommand>(&command);
        return cap != nullptr &&
               std::abs(cap->rect.width - (26.0F * 1.15F * 1.5F)) < 0.01F &&
               std::abs(cap->rect.height - (14.0F * 1.15F * 1.5F)) < 0.01F &&
               std::abs(cap->rect.Bottom() - themed_seek->track.Bottom()) <
                   0.01F;
      }));
  themed_seek->region = {};
  model.focus.target.reset();
  model.modes.layout = umbra::ui::Layout::kDesktop;
  model.progress.rest = umbra::ui::ProgressRest::kHidden;
  model.progress.wake = umbra::ui::ProgressWake::kProximity;
  model.progress.proximity_px = 24;
  input.interaction.pointer = Point{track_centre.x, track_centre.y + 20};
  EXPECT_FLOAT_EQ(played_height(compose_at(455'000)), 8);
  model.progress.proximity_px = 10;
  EXPECT_FLOAT_EQ(played_height(compose_at(456'000)), 0);

  themed_seek->region = "edge";
  themed_seek->track.height = 16;
  input.chrome_motion = nullptr;
  model.progress.proximity_px = 1;
  input.interaction.pointer =
      Point{track_centre.x, themed_seek->track.Bottom() - 1};
  const DrawList edge_hover = compose_at(457'000);
  EXPECT_TRUE(std::ranges::any_of(
      edge_hover.Commands(), [&](const DrawCommand& command) {
        const auto* box = std::get_if<RoundedRectCommand>(&command);
        return box != nullptr && box->fill == style_.played &&
               box->rect.height == 8 &&
               box->rect.Bottom() == themed_seek->track.Bottom();
      }));
}

TEST_F(ProgressTrackTest, TheThemedTrackIsLargerOnATelevision) {
  Configure(umbra::ui::ProgressRest::kLine, umbra::ui::ProgressKnob::kAlways,
            umbra::ui::ProgressWake::kHover, umbra::ui::IdleMode::kProgress);
  layout_ = Compute(testing::Playing, Size{960, 540});
  umbra::ui::ViewModel model = *snapshot_;
  model.modes.layout = umbra::ui::Layout::kTv;
  model.progress.style = umbra::ui::ProgressStyle{
      .rest_height_px = 4, .awake_height_px = 8, .near_opacity = 0.2};
  const FrameInput input = InputFor(model);
  const auto* seek = layout_.Find(umbra::ui::ControlId::kSeekBar);
  ASSERT_NE(seek, nullptr);
  std::vector<float> heights;
  const DrawList list = Compose(input);
  for (const DrawCommand& command : list.Commands()) {
    if (const auto* box = std::get_if<RoundedRectCommand>(&command);
        box != nullptr && box->fill == style_.played &&
        box->rect.Centre().y == seek->track.Centre().y) {
      heights.push_back(box->rect.height);
    }
  }
  EXPECT_EQ(heights, (std::vector<float>{6, 21}));
}

TEST_F(ProgressTrackTest, ShadowsSitBehindIconsTimeAndThePlayedLine) {
  layout_ = Compute(testing::Playing, Size{480, 270});
  umbra::ui::ViewModel model = *snapshot_;
  model.progress.style =
      umbra::ui::ProgressStyle{.rest_height_px = 4, .awake_height_px = 8};
  FrameInput input = InputFor(model);
  const auto shadows = [&] {
    std::array<std::size_t, 3> count{};
    const DrawList list = Compose(input);
    for (const DrawCommand& command : list.Commands()) {
      const auto black = [](const Rgba& colour) {
        return colour.red == 0 && colour.green == 0 && colour.blue == 0 &&
               colour.alpha > 0 && colour.alpha < 0.2F;
      };
      if (const auto* icon = std::get_if<IconCommand>(&command)) {
        count[0] += icon->shadow.has_value() ? 1 : 0;
      } else if (const auto* glyph = std::get_if<GlyphCommand>(&command)) {
        count[1] += black(glyph->color) ? 1 : 0;
      } else if (const auto* box = std::get_if<RoundedRectCommand>(&command)) {
        count[2] += black(box->fill) ? 1 : 0;
      }
    }
    return count;
  };
  const std::array<std::size_t, 3> none{};
  EXPECT_EQ(shadows(), none);
  model.layout.active = true;
  model.layout.shadows = true;
  for (const std::size_t count : shadows()) {
    EXPECT_GT(count, 0U);
  }
  input.high_contrast = true;
  EXPECT_EQ(shadows(), none);
}

TEST_F(ProgressTrackTest, ATelevisionFillsTheFocusedButtonWhite) {
  layout_ = Compute(testing::Focused, Size{960, 540});
  umbra::ui::ViewModel model = *snapshot_;
  model.layout.active = true;
  model.layout.shadows = true;
  FrameInput input = InputFor(model);
  const ControlLayout* play = layout_.Find(umbra::ui::ControlId::kPlayPause);
  ASSERT_NE(play, nullptr);
  const auto seen = [&] {
    std::array<std::size_t, 3> count{};
    const DrawList list = Compose(input);
    for (const DrawCommand& command : list.Commands()) {
      if (const auto* box = std::get_if<RoundedRectCommand>(&command)) {
        const bool ring =
            box->border_width > 0 && box->border == style_.focus_ring;
        const bool disc = box->border_width == 0 &&
                          box->fill == style_.focus_ring &&
                          box->rect.width == box->rect.height &&
                          box->rect.width > play->icon.width * 1.5F;
        count[0] += ring ? 1 : 0;
        count[1] += disc ? 1 : 0;
      } else if (const auto* icon = std::get_if<IconCommand>(&command)) {
        count[2] += icon->color == kTvFocusInk ? 1 : 0;
      }
    }
    return count;
  };
  EXPECT_EQ(seen(), (std::array<std::size_t, 3>{0, 1, 1}));
  model.modes.focus_ring = true;
  EXPECT_EQ(seen(), (std::array<std::size_t, 3>{1, 0, 0}));
  model.modes.layout = umbra::ui::Layout::kTv;
  EXPECT_EQ(seen(), (std::array<std::size_t, 3>{0, 1, 1}));
  input.high_contrast = true;
  EXPECT_EQ(seen(), (std::array<std::size_t, 3>{1, 0, 0}));
}

TEST(ShadowTest, TheTapsAddUpToTheShadow) {
  float clear = 1;
  for (const ShadowTap& tap : kShadowTaps) {
    clear *= 1 - ShadowTapAlpha(0.4F, tap);
  }
  EXPECT_NEAR(1 - clear, 0.4F, 0.0001F);
}

TEST_F(ProgressTrackTest, HighContrastKeepsTheThemeTokensForTheTrackAndShade) {
  Configure(umbra::ui::ProgressRest::kLine, umbra::ui::ProgressKnob::kAwake,
            umbra::ui::ProgressWake::kHover, umbra::ui::IdleMode::kProgress);
  layout_ = Compute(testing::Playing, Size{480, 270});
  umbra::ui::ViewModel model = *snapshot_;
  FrameInput input = InputFor(model);
  input.high_contrast = true;
  const DrawList plain = Compose(input);
  model.progress.style = umbra::ui::ProgressStyle{.rest_height_px = 4,
                                                  .awake_height_px = 8,
                                                  .rest_opacity = 0,
                                                  .near_opacity = 0};
  model.progress.bottom_shade = umbra::ui::BottomShade{.height = 0.42};
  EXPECT_TRUE(Compose(input).Commands() == plain.Commands());
  EXPECT_GT(Fills(plain, style_.track), 0U);
  EXPECT_GT(Fills(plain, style_.scrim), 0U);
  input.high_contrast = false;
  EXPECT_FALSE(Compose(input).Commands() == plain.Commands());
}

TEST_F(ComposeTest, TheShadeUsesPlayerWidthAndGivesWayToGlassAndAds) {
  layout_ = Compute(testing::Playing, Size{480, 270});
  umbra::ui::ViewModel model = *snapshot_;
  model.progress.bottom_shade = umbra::ui::BottomShade{.height = 0.42,
                                                       .rest_strength = 1,
                                                       .near_strength = 1,
                                                       .smallest_height = 0.6};
  FrameInput input;
  input.view_model = &model;
  input.layout = &layout_;
  input.style = &style_;
  input.shaper = &Shaper();
  input.catalogue = &catalogue_;
  input.chrome_alpha = 1;
  input.viewport = layout_.viewport;
  const auto shade_height = [&] {
    const DrawList list = Compose(input);
    for (const DrawCommand& command : list.Commands()) {
      if (const auto* shade = std::get_if<ShadeCommand>(&command)) {
        EXPECT_FLOAT_EQ(shade->rect.Bottom(), input.viewport.height);
        EXPECT_FLOAT_EQ(shade->rect.width, input.viewport.width);
        return shade->rect.height;
      }
    }
    return 0.0F;
  };
  EXPECT_FLOAT_EQ(shade_height(), 270 * 0.42F);
  input.high_contrast = true;
  EXPECT_FLOAT_EQ(shade_height(), 0);
  input.high_contrast = false;
  input.viewport = Size{239, 160};
  EXPECT_FLOAT_EQ(shade_height(), 160 * 0.6F);
  input.viewport = Size{240, 160};
  EXPECT_FLOAT_EQ(shade_height(), 160 * 0.42F);
  input.viewport = Size{160, 240};
  EXPECT_FLOAT_EQ(shade_height(), 240 * 0.42F);
  const auto surface = std::ranges::find_if(
      layout_.surfaces,
      [](const SurfaceArea& area) { return area.region == "bottom"; });
  ASSERT_NE(surface, layout_.surfaces.end());
  style_.surfaces[surface->surface] = Glass();
  EXPECT_FLOAT_EQ(shade_height(), 0);
  style_.surfaces.erase(surface->surface);
  layout_.surfaces.push_back(SurfaceArea{
      .area = surface->area, .surface = "edge-glass", .region = "edge"});
  style_.surfaces["edge-glass"] = Glass();
  EXPECT_FLOAT_EQ(shade_height(), 0);
  EXPECT_GT(Fills(Compose(input), style_.scrim), 0U);
  layout_.surfaces.pop_back();
  EXPECT_GT(shade_height(), 0);
  model.modes.ad_active = true;
  EXPECT_FLOAT_EQ(shade_height(), 0);
}

TEST_F(ComposeTest, FullscreenSlideFadesTheShadeControlsCentrePlayAndCaptions) {
  theme_layout_ = testing::ExampleLayout("thread", "inline");
  configure_ = [](umbra::ui::UiConfig& config) {
    config.centre_play = umbra::ui::CentrePlay::kDisc;
  };
  layout_ = Compute(testing::Paused, Size{960, 540});
  ASSERT_TRUE(layout_.centre_play && layout_.centre_play->shown);
  umbra::ui::ViewModel model = *snapshot_;
  model.layout.glass = umbra::ui::ControlGlass::kAwake;
  model.progress.bottom_shade = umbra::ui::BottomShade{
      .height = 0.42, .rest_strength = 1, .near_strength = 1};
  const auto captions = umbra::player::WebVttParser::Parse(
      "WEBVTT\n\n00:00.000 --> 00:02.000\nCaption\n");
  ASSERT_FALSE(captions.cues.empty());
  FrameInput input;
  input.view_model = &model;
  input.layout = &layout_;
  input.style = &style_;
  input.shaper = &Shaper();
  input.catalogue = &catalogue_;
  input.chrome_alpha = 1;
  input.viewport = layout_.viewport;
  input.captions = &captions.cues;
  input.media_time_us = 1'000'000;
  const DrawList visible = Compose(input);
  input.slide_chrome_opacity = 0.5F;
  const DrawList sliding = Compose(input);
  const auto shade = [](const DrawList& list) {
    for (const DrawCommand& command : list.Commands()) {
      if (const auto* gradient = std::get_if<ShadeCommand>(&command)) {
        return gradient->bottom_alpha;
      }
    }
    return 0.0F;
  };
  ASSERT_GT(shade(visible), 0);
  EXPECT_FLOAT_EQ(shade(sliding), shade(visible) * 0.5F);
  std::vector<float> opacity{1};
  int groups = 0;
  bool centre = false;
  for (const DrawCommand& command : sliding.Commands()) {
    if (const auto* motion = std::get_if<PushMotionCommand>(&command)) {
      opacity.push_back(opacity.back() * motion->opacity);
      if (motion->opacity == 0.5F && motion->transform == Affine{}) {
        ++groups;
      }
    } else if (std::holds_alternative<PopMotionCommand>(command)) {
      opacity.pop_back();
    } else if (const auto* icon = std::get_if<IconCommand>(&command)) {
      EXPECT_FLOAT_EQ(opacity.back(), 0.5F);
      centre |= icon->rect == layout_.centre_play->icon;
    } else if (std::holds_alternative<GlyphCommand>(command)) {
      EXPECT_FLOAT_EQ(opacity.back(), 0.5F);
    }
  }
  EXPECT_EQ(groups, 2);
  EXPECT_TRUE(centre);
}

TEST_F(ProgressTrackTest, ARestingTrackFollowsTheRestLook) {
  struct Case {
    umbra::ui::ProgressRest rest = umbra::ui::ProgressRest::kHidden;
    TrackParts expected;
  };
  const std::array<Case, 3> cases{
      {{.rest = umbra::ui::ProgressRest::kHidden, .expected = {}},
       {.rest = umbra::ui::ProgressRest::kLine,
        .expected = {.track = true, .played = true}},
       {.rest = umbra::ui::ProgressRest::kBuffered,
        .expected = {.track = true, .buffered = true, .played = true}}}};
  for (const Case& entry : cases) {
    Configure(entry.rest, umbra::ui::ProgressKnob::kAwake,
              umbra::ui::ProgressWake::kHover, umbra::ui::IdleMode::kHidden);
    const DrawList list = Run(testing::Playing, 1.0F);
    EXPECT_EQ(Parts(list), entry.expected) << static_cast<int>(entry.rest);
  }
}

TEST_F(ProgressTrackTest, AnAwakeTrackShowsEveryPart) {
  Configure(umbra::ui::ProgressRest::kHidden, umbra::ui::ProgressKnob::kAwake,
            umbra::ui::ProgressWake::kAlways, umbra::ui::IdleMode::kHidden);
  const DrawList list = Run(testing::Playing, 1.0F);
  EXPECT_EQ(
      Parts(list),
      (TrackParts{
          .track = true, .buffered = true, .played = true, .knob = true}));
}

TEST_F(ProgressTrackTest, TouchShowsTheTrackWithoutHoverWhenChromeIsVisible) {
  Configure(umbra::ui::ProgressRest::kHidden, umbra::ui::ProgressKnob::kAwake,
            umbra::ui::ProgressWake::kHover, umbra::ui::IdleMode::kProgress);
  EXPECT_FALSE(Parts(Run(testing::Playing, 1.0F)).track);
  EXPECT_TRUE(
      Parts(Run(testing::Playing, 1.0F, 0, Locale::kEnglish, true)).knob);
  EXPECT_FALSE(
      Parts(Run(PlayingWithHiddenControls, 0, 0, Locale::kEnglish, true))
          .track);
}

TEST_F(ProgressTrackTest, TheKnobSettingDecidesTheKnob) {
  const auto knob = [this](umbra::ui::ProgressKnob setting,
                           umbra::ui::ProgressWake wake) {
    Configure(umbra::ui::ProgressRest::kBuffered, setting, wake,
              umbra::ui::IdleMode::kHidden);
    const DrawList list = Run(testing::Playing, 1.0F);
    return Parts(list).knob;
  };
  using umbra::ui::ProgressKnob;
  using umbra::ui::ProgressWake;
  EXPECT_TRUE(knob(ProgressKnob::kAlways, ProgressWake::kHover));
  EXPECT_FALSE(knob(ProgressKnob::kAwake, ProgressWake::kHover));
  EXPECT_FALSE(knob(ProgressKnob::kNever, ProgressWake::kAlways));
}

TEST_F(ProgressTrackTest, AnIdleTrackStaysWhenTheControlsHide) {
  Configure(umbra::ui::ProgressRest::kLine, umbra::ui::ProgressKnob::kAwake,
            umbra::ui::ProgressWake::kHover, umbra::ui::IdleMode::kProgress);
  const DrawList list = Run(PlayingWithHiddenControls, 0.0F);
  ASSERT_NE(layout_.Find(umbra::ui::ControlId::kSeekBar), nullptr);
  EXPECT_EQ(layout_.Find(umbra::ui::ControlId::kPlayPause), nullptr);
  EXPECT_FALSE(layout_.time_box.has_value());
  EXPECT_EQ(Parts(list), (TrackParts{.track = true, .played = true}));
}

TEST_F(ProgressTrackTest, AHiddenIdleStateDropsTheTrackWithTheControls) {
  Configure(umbra::ui::ProgressRest::kLine, umbra::ui::ProgressKnob::kAlways,
            umbra::ui::ProgressWake::kAlways, umbra::ui::IdleMode::kHidden);
  const DrawList list = Run(PlayingWithHiddenControls, 0.0F);
  EXPECT_EQ(layout_.Find(umbra::ui::ControlId::kSeekBar), nullptr);
  EXPECT_TRUE(list.Empty()) << list.Describe();
}

template <typename T>
const T* IntentOf(const std::vector<umbra::ui::Input>& inputs) {
  for (const umbra::ui::Input& input : inputs) {
    if (const auto* intent = std::get_if<umbra::ui::Intent>(&input)) {
      if (const T* found = std::get_if<T>(intent)) {
        return found;
      }
    }
  }
  return nullptr;
}

TEST_F(ProgressTrackTest, ThePointerReportsItsDistanceFromTheTrack) {
  const Layout layout = Compute(testing::Playing, Size{480, 270});
  const ControlLayout* seek = layout.Find(umbra::ui::ControlId::kSeekBar);
  ASSERT_NE(seek, nullptr);
  InputTranslator translator;
  const auto distance = [&](float x, float y) -> std::optional<double> {
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.x = x;
    event.motion.y = y;
    const auto inputs = translator.Translate(event, layout, true);
    const auto* track = IntentOf<umbra::ui::PointerTrackDistance>(inputs);
    return track == nullptr ? std::nullopt
                            : std::optional<double>(track->distance_px);
  };
  const Point centre = seek->track.Centre();
  EXPECT_EQ(distance(centre.x, centre.y), 0.0);
  EXPECT_EQ(distance(centre.x, seek->hit.y), 0.0);
  EXPECT_EQ(distance(centre.x, seek->track.y - 100), 100.0);
  SDL_Event leave{};
  leave.type = SDL_EVENT_WINDOW_MOUSE_LEAVE;
  const auto inputs = translator.Translate(leave, layout, true);
  EXPECT_NE(IntentOf<umbra::ui::PointerLeft>(inputs), nullptr);
}

class MenuInputTest : public LayoutTest {
 protected:
  std::vector<umbra::ui::Input> Click(Point point,
                                      InputTranslator& translator) {
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    event.button.button = SDL_BUTTON_LEFT;
    event.button.x = point.x;
    event.button.y = point.y;
    std::vector<umbra::ui::Input> all =
        translator.Translate(event, layout_, true);
    event.type = SDL_EVENT_MOUSE_BUTTON_UP;
    for (umbra::ui::Input& input : translator.Translate(event, layout_, true)) {
      all.push_back(std::move(input));
    }
    return all;
  }

  template <typename T>
  static std::size_t Count(const std::vector<umbra::ui::Input>& inputs) {
    std::size_t count = 0;
    for (const umbra::ui::Input& input : inputs) {
      const auto* intent = std::get_if<umbra::ui::Intent>(&input);
      if (intent != nullptr && std::holds_alternative<T>(*intent)) {
        ++count;
      }
    }
    return count;
  }

  template <typename T>
  static const T* First(const std::vector<umbra::ui::Input>& inputs) {
    for (const umbra::ui::Input& input : inputs) {
      const auto* intent = std::get_if<umbra::ui::Intent>(&input);
      if (intent != nullptr) {
        if (const auto* found = std::get_if<T>(intent)) {
          return found;
        }
      }
    }
    return nullptr;
  }

  Layout layout_;
};

TEST_F(MenuInputTest, ClickingARowPicksItAndNothingElseHappens) {
  layout_ = Compute(MenuOpen, Size{480, 270});
  InputTranslator translator;
  const auto inputs = Click(layout_.menu->rows[1].hit.Centre(), translator);
  const auto* pick = First<umbra::ui::MenuPick>(inputs);
  ASSERT_NE(pick, nullptr);
  EXPECT_EQ(pick->index, 1U);
  EXPECT_EQ(Count<umbra::ui::TogglePlay>(inputs), 0U);
  EXPECT_EQ(Count<umbra::ui::OpenMenu>(inputs), 0U);
}

TEST_F(MenuInputTest, ClickingTheBackRowStepsOutOfTheSubmenu) {
  layout_ = Compute(MenuInQuality, Size{480, 270});
  InputTranslator translator;
  const auto inputs = Click(layout_.menu->rows[0].hit.Centre(), translator);
  EXPECT_EQ(Count<umbra::ui::MenuBack>(inputs), 1U);
  EXPECT_EQ(Count<umbra::ui::MenuPick>(inputs), 0U);
}

TEST_F(MenuInputTest, ClickingCloseInAFullPlayerMenuClosesTheWholeMenu) {
  layout_ = Compute(MenuInQuality, Size{479, 270});
  ASSERT_TRUE(layout_.menu && layout_.menu->close);
  InputTranslator translator;
  const auto inputs = Click(layout_.menu->close->hit.Centre(), translator);
  EXPECT_EQ(Count<umbra::ui::MenuBack>(inputs), 0U);
  EXPECT_EQ(Count<umbra::ui::OpenMenu>(inputs), 1U);
  for (const auto& input : inputs) {
    harness_->Send(input);
  }
  EXPECT_FALSE(harness_->Snapshot()->menu.open);
}

TEST_F(MenuInputTest, ShortMenuSwipeCancelsTheStartingItem) {
  layout_ = Compute(MenuOpen, Size{339, 192});
  ASSERT_TRUE(layout_.menu);
  ASSERT_FALSE(layout_.menu->rows.empty());
  const Point start = layout_.menu->rows.front().hit.Centre();
  InputTranslator translator;
  SDL_Event press{};
  press.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  press.button.button = SDL_BUTTON_LEFT;
  press.button.which = SDL_TOUCH_MOUSEID;
  press.button.x = start.x;
  press.button.y = start.y;
  static_cast<void>(translator.Translate(press, layout_, true));

  SDL_Event move{};
  move.type = SDL_EVENT_MOUSE_MOTION;
  move.motion.which = SDL_TOUCH_MOUSEID;
  move.motion.x = start.x;
  move.motion.y = start.y + 12;
  EXPECT_EQ(
      Count<umbra::ui::MenuNavigate>(translator.Translate(move, layout_, true)),
      0U);

  press.type = SDL_EVENT_MOUSE_BUTTON_UP;
  press.button.y = move.motion.y;
  static_cast<void>(translator.Translate(press, layout_, true));
  SDL_Event lift{};
  lift.type = SDL_EVENT_FINGER_UP;
  lift.tfinger.x = start.x / layout_.viewport.width;
  lift.tfinger.y = move.motion.y / layout_.viewport.height;
  EXPECT_EQ(
      Count<umbra::ui::MenuPick>(translator.Translate(lift, layout_, true)),
      0U);
}

TEST_F(MenuInputTest, SwipingAFullPlayerMenuMovesFocusWithoutPickingAnItem) {
  layout_ = Compute(MenuInQuality, Size{339, 192});
  ASSERT_TRUE(layout_.menu);
  ASSERT_FALSE(layout_.menu->rows.empty());
  InputTranslator translator;
  const MenuRowLayout& row = layout_.menu->rows.back();
  const Point start = row.hit.Centre();
  SDL_Event press{};
  press.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  press.button.button = SDL_BUTTON_LEFT;
  press.button.which = SDL_TOUCH_MOUSEID;
  press.button.x = start.x;
  press.button.y = start.y;
  static_cast<void>(translator.Translate(press, layout_, true));

  SDL_Event move{};
  move.type = SDL_EVENT_MOUSE_MOTION;
  move.motion.which = SDL_TOUCH_MOUSEID;
  move.motion.x = start.x;
  move.motion.y = start.y - row.hit.height;
  const auto movement = translator.Translate(move, layout_, true);
  const auto* navigate = First<umbra::ui::MenuNavigate>(movement);
  ASSERT_NE(navigate, nullptr);
  EXPECT_EQ(navigate->direction, umbra::ui::Direction::kDown);

  press.type = SDL_EVENT_MOUSE_BUTTON_UP;
  press.button.y = move.motion.y;
  static_cast<void>(translator.Translate(press, layout_, true));
  SDL_Event lift{};
  lift.type = SDL_EVENT_FINGER_UP;
  lift.tfinger.x = start.x / layout_.viewport.width;
  lift.tfinger.y = move.motion.y / layout_.viewport.height;
  EXPECT_EQ(
      Count<umbra::ui::MenuPick>(translator.Translate(lift, layout_, true)),
      0U);
}

TEST_F(MenuInputTest, APressThatLeavesTheRowBeforeReleaseDoesNotPick) {
  layout_ = Compute(MenuOpen, Size{480, 270});
  InputTranslator translator;
  SDL_Event event{};
  event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  event.button.button = SDL_BUTTON_LEFT;
  const Point first = layout_.menu->rows[0].hit.Centre();
  const Point second = layout_.menu->rows[1].hit.Centre();
  event.button.x = first.x;
  event.button.y = first.y;
  static_cast<void>(translator.Translate(event, layout_, true));
  event.type = SDL_EVENT_MOUSE_BUTTON_UP;
  event.button.x = second.x;
  event.button.y = second.y;
  EXPECT_EQ(
      Count<umbra::ui::MenuPick>(translator.Translate(event, layout_, true)),
      0U);
}

TEST_F(MenuInputTest,
       ClickingTheVideoOutsideThePanelClosesTheMenuWithoutPausing) {
  layout_ = Compute(MenuOpen, Size{480, 270});
  InputTranslator translator;
  const auto inputs = Click(Point{20, 20}, translator);
  EXPECT_EQ(Count<umbra::ui::OpenMenu>(inputs), 1U);
  EXPECT_EQ(Count<umbra::ui::TogglePlay>(inputs), 0U);
}

TEST_F(MenuInputTest, ClickingAControlWithTheMenuOpenStillActivatesTheControl) {
  layout_ = Compute(MenuOpen, Size{620, 270});
  InputTranslator translator;
  const ControlLayout* mute = layout_.Find(umbra::ui::ControlId::kMute);
  ASSERT_NE(mute, nullptr);
  const auto inputs = Click(mute->hit.Centre(), translator);
  const auto* activate = First<umbra::ui::Activate>(inputs);
  ASSERT_NE(activate, nullptr);
  EXPECT_EQ(activate->id, umbra::ui::ControlId::kMute);
  EXPECT_EQ(Count<umbra::ui::OpenMenu>(inputs), 0U);
}

TEST_F(MenuInputTest, ThePanelShowsTheFocusRingOnlyAfterAKeyPress) {
  settings_menu_ = "panel";
  layout_ = Compute(MenuOpen, Size{960, 540});
  InputTranslator translator;
  const auto rings = [this, &translator] {
    DrawList list;
    PaintMenu(list, *layout_.menu, style_, translator.GetInteraction(), 1);
    return std::ranges::count_if(
        list.Commands(), [this](const DrawCommand& command) {
          const auto* box = std::get_if<RoundedRectCommand>(&command);
          return box != nullptr && box->border_width > 0 &&
                 box->border == style_.focus_ring;
        });
  };
  static_cast<void>(Click(Point{5, 5}, translator));
  EXPECT_EQ(rings(), 0);
  SDL_Event key{};
  key.type = SDL_EVENT_KEY_DOWN;
  key.key.key = SDLK_DOWN;
  static_cast<void>(translator.Translate(key, layout_, true));
  EXPECT_EQ(rings(), 1);
}

TEST_F(MenuInputTest, HoveringARowTracksItAndLeavingClearsIt) {
  layout_ = Compute(MenuOpen, Size{480, 270});
  InputTranslator translator;
  SDL_Event event{};
  event.type = SDL_EVENT_MOUSE_MOTION;
  const Point over = layout_.menu->rows[1].hit.Centre();
  event.motion.x = over.x;
  event.motion.y = over.y;
  static_cast<void>(translator.Translate(event, layout_, true));
  EXPECT_EQ(translator.GetInteraction().menu_row,
            std::optional<std::size_t>(1));
  EXPECT_FALSE(translator.GetInteraction().hover.has_value());
  event.motion.x = 5;
  event.motion.y = 5;
  static_cast<void>(translator.Translate(event, layout_, true));
  EXPECT_FALSE(translator.GetInteraction().menu_row.has_value());
}

TEST_F(MenuInputTest, TheWheelOverThePanelMovesTheHighlightInsteadOfTheVolume) {
  layout_ = Compute(MenuOpen, Size{480, 270});
  InputTranslator translator;
  SDL_Event event{};
  event.type = SDL_EVENT_MOUSE_WHEEL;
  const Point over = layout_.menu->rows[0].hit.Centre();
  event.wheel.mouse_x = over.x;
  event.wheel.mouse_y = over.y;
  event.wheel.y = -1;
  event.wheel.integer_y = -1;
  auto inputs = translator.Translate(event, layout_, true);
  const auto* navigate = First<umbra::ui::MenuNavigate>(inputs);
  ASSERT_NE(navigate, nullptr);
  EXPECT_EQ(navigate->direction, umbra::ui::Direction::kDown);
  EXPECT_EQ(Count<umbra::ui::VolumeSteps>(inputs), 0U);
  event.wheel.mouse_x = 5;
  event.wheel.mouse_y = 5;
  inputs = translator.Translate(event, layout_, true);
  EXPECT_TRUE(inputs.empty());
}

TEST_F(MenuInputTest, ClicksReachThePlayerMenuEndToEnd) {
  harness_ = std::make_unique<umbra::ui::Harness>();
  MenuOpen(*harness_);
  snapshot_ = harness_->Snapshot();
  style_ = testing::ThemeStyle();
  catalogue_ = StringCatalogue{};
  LayoutInput input;
  input.viewport = Size{480, 480};
  input.view_model = snapshot_.get();
  input.style = &style_;
  input.shaper = &Shaper();
  input.catalogue = &catalogue_;
  layout_ = ComputeLayout(input);
  InputTranslator translator;
  for (const umbra::ui::Input& click :
       Click(layout_.menu->rows[0].hit.Centre(), translator)) {
    harness_->Send(std::get<umbra::ui::Intent>(click));
  }
  ASSERT_EQ(harness_->Snapshot()->menu.path, std::vector<std::uint32_t>{0});
  snapshot_ = harness_->Snapshot();
  input.view_model = snapshot_.get();
  layout_ = ComputeLayout(input);
  ASSERT_TRUE(layout_.menu.has_value());
  ASSERT_EQ(layout_.menu->rows.size(), 3U);
  for (const umbra::ui::Input& click :
       Click(layout_.menu->rows[2].hit.Centre(), translator)) {
    harness_->Send(std::get<umbra::ui::Intent>(click));
  }
  const auto effects = harness_->Effects();
  const auto choice = std::ranges::find_if(
      effects, [](const umbra::ui::SequencedEffect& effect) {
        return std::holds_alternative<umbra::ui::MenuChoice>(effect.effect);
      });
  ASSERT_NE(choice, effects.end());
  EXPECT_EQ(std::get<umbra::ui::MenuChoice>(choice->effect).item_id,
            "audio:a-es");
  EXPECT_FALSE(harness_->Snapshot()->menu.open);
}

TEST_F(ComposeTest, TheMenuPanelAndItsRowsArePainted) {
  const DrawList list = Run(MenuOpen, 1.0F);
  const Style style = style_;
  ASSERT_TRUE(layout_.menu.has_value());
  bool panel = false;
  std::size_t glyphs = 0;
  for (const DrawCommand& command : list.Commands()) {
    if (const auto* box = std::get_if<RoundedRectCommand>(&command)) {
      if (box->rect == layout_.menu->panel) {
        panel = true;
        EXPECT_EQ(box->fill, style.elevated);
        EXPECT_EQ(box->border, style.border);
      }
    }
    if (std::holds_alternative<GlyphCommand>(command)) {
      ++glyphs;
    }
  }
  EXPECT_TRUE(panel);
  EXPECT_GT(glyphs, 10U);
  const DrawList closed = Run(testing::Playing, 1.0F);
  EXPECT_LT(closed.Size(), list.Size());
}

TEST_F(ComposeTest, TheSelectedChoiceGetsAnAccentDotAndTheHoverRowAFill) {
  layout_ = Compute(MenuInQuality, Size{480, 480});
  ASSERT_TRUE(layout_.menu.has_value());
  const Style style = style_;
  FrameInput input;
  input.view_model = snapshot_.get();
  input.layout = &layout_;
  input.style = &style_;
  input.shaper = &Shaper();
  input.catalogue = &catalogue_;
  input.chrome_alpha = 1.0F;
  input.interaction.menu_row = 2;
  const DrawList list = Compose(input);
  std::size_t dots = 0;
  bool hover_fill = false;
  for (const DrawCommand& command : list.Commands()) {
    if (const auto* icon = std::get_if<IconCommand>(&command)) {
      if (icon->icon == IconId::kDot && icon->color == style.accent) {
        ++dots;
      }
    }
    if (const auto* box = std::get_if<RoundedRectCommand>(&command)) {
      if (box->fill == style.hover.background &&
          layout_.menu->rows[2].hit.Inflated(-style.tight) == box->rect) {
        hover_fill = true;
      }
    }
  }
  EXPECT_EQ(dots, 1U);
  EXPECT_TRUE(hover_fill);
}

TEST_F(ComposeTest, TheMenuFadesWithTheChrome) {
  const DrawList list = Run(MenuOpen, 0.5F);
  const Style style = style_;
  bool faded_panel = false;
  for (const DrawCommand& command : list.Commands()) {
    if (const auto* box = std::get_if<RoundedRectCommand>(&command)) {
      if (layout_.menu.has_value() && box->rect == layout_.menu->panel) {
        faded_panel = box->fill == Scaled(style.elevated, 0.5F);
      }
    }
  }
  EXPECT_TRUE(faded_panel);
}

class OverlayBuilderTest : public ::testing::Test {
 protected:
  static std::shared_ptr<UiOverlayBuilder> MakeBuilder(int atlas_size = 256) {
    const std::shared_ptr<const FontFace> face =
        *FontFace::Create(EmbeddedFontData());
    return *UiOverlayBuilder::Create(face, atlas_size);
  }

  static std::uint32_t GlyphOf(char letter) {
    const ShapedText shaped =
        Shaper().Shape(std::string(1, letter), TextDirection::kLeftToRight);
    return shaped.glyphs.front().glyph;
  }

  static DrawList TextList(char letter, float size) {
    DrawList list;
    list.DrawGlyph(GlyphOf(letter), Point{10.0F, 40.0F}, size,
                   Rgba{1.0F, 1.0F, 1.0F, 1.0F});
    return list;
  }

  static penumbra::desktop::OverlayTargetInfo Target(float density = 1.0F) {
    return penumbra::desktop::OverlayTargetInfo{
        .pixels = penumbra::desktop::PixelSize{.width = 200, .height = 100},
        .pixel_density = density};
  }

  static const penumbra::desktop::OverlayAtlasUpdate* Find(
      const penumbra::desktop::OverlayFrame& frame,
      penumbra::desktop::OverlayAtlas atlas) {
    for (const penumbra::desktop::OverlayAtlasUpdate& update :
         frame.atlas_updates) {
      if (update.atlas == atlas) {
        return &update;
      }
    }
    return nullptr;
  }
};

TEST_F(OverlayBuilderTest, BuildsContinuousShadeWithTwoQuads) {
  auto builder = MakeBuilder();
  DrawList list;
  list.DrawShade(ShadeCommand{.rect = Rect{0, 60, 200, 40},
                              .middle_alpha = 0.26F,
                              .bottom_alpha = 0.68F});
  builder->SetDrawList(std::move(list));
  const auto result = builder->BuildOverlay(Target());
  ASSERT_TRUE(result.ok()) << result.status();
  const auto vertices = result->vertices;
  ASSERT_EQ(vertices.size(), 12U);
  EXPECT_FLOAT_EQ(vertices[0].y, 60);
  EXPECT_FLOAT_EQ(vertices[0].alpha, 0);
  EXPECT_FLOAT_EQ(vertices[2].y, 78);
  EXPECT_FLOAT_EQ(vertices[2].alpha, 0.26F);
  EXPECT_FLOAT_EQ(vertices[6].y, vertices[2].y);
  EXPECT_FLOAT_EQ(vertices[6].alpha, vertices[2].alpha);
  EXPECT_FLOAT_EQ(vertices[8].y, 100);
  EXPECT_FLOAT_EQ(vertices[8].alpha, 0.68F);
}

TEST_F(OverlayBuilderTest, ACutBarLeavesARoundGap) {
  auto builder = MakeBuilder();
  DrawList list;
  list.DrawCutBar(CutBarCommand{.rect = Rect{20, 40, 160, 8},
                                .radius = 4,
                                .fill = Rgba{1, 1, 1, 0.5F},
                                .cuts = {Point{100, 44}},
                                .cut_radius = 7});
  builder->SetDrawList(std::move(list));
  const auto result = builder->BuildOverlay(Target());
  ASSERT_TRUE(result.ok()) << result.status();
  ASSERT_FALSE(result->vertices.empty());
  float nearest = 1000;
  float furthest = 0;
  for (const auto& vertex : result->vertices) {
    const float distance = std::hypot(vertex.x - 100, vertex.y - 44);
    nearest = std::min(nearest, distance);
    furthest = std::max(furthest, std::abs(vertex.x - 100));
    if (distance < 7) {
      EXPECT_FLOAT_EQ(vertex.alpha, 0);
    }
  }
  EXPECT_NEAR(nearest, 6.5F, 0.2F);
  EXPECT_FLOAT_EQ(furthest, 81);
}

TEST_F(OverlayBuilderTest, ASoftShadowFadesOutsideItsBoxAndLeavesItClear) {
  auto builder = MakeBuilder();
  DrawList list;
  const Rect box{50, 30, 100, 40};
  list.DrawSoftShadow(SoftShadowCommand{
      .rect = box, .radius = 10, .offset = 4, .sigma = 5, .alpha = 0.4F});
  builder->SetDrawList(std::move(list));
  const auto result = builder->BuildOverlay(Target());
  ASSERT_TRUE(result.ok()) << result.status();
  ASSERT_FALSE(result->vertices.empty());
  const Point centre = box.Centre();
  float below = 0;
  float above = 0;
  for (const auto& vertex : result->vertices) {
    const float inside = std::max(std::abs(vertex.x - centre.x) - 40,
                                  std::abs(vertex.y - centre.y) - 10);
    EXPECT_GE(inside, 0);
    EXPECT_GE(vertex.alpha, 0);
    EXPECT_LE(vertex.alpha, 0.4F);
    if (std::abs(vertex.x - centre.x) < 30) {
      if (std::abs(vertex.y - box.Bottom()) < 0.01F) {
        below = vertex.alpha;
      } else if (std::abs(vertex.y - box.y) < 0.01F) {
        above = vertex.alpha;
      }
    }
  }
  EXPECT_NEAR(below, 0.4F * 0.788F, 0.01F);
  EXPECT_NEAR(above, 0.4F * 0.212F, 0.01F);
  EXPECT_FLOAT_EQ(result->vertices.back().alpha, 0);
}

TEST_F(OverlayBuilderTest,
       KeepsFaceLocalGlyphIdsSeparateUntilTheSourceChanges) {
  const auto fonts = std::make_shared<const CaptionFonts>(InterAttachment());
  const auto* face = fonts->Match("Inter", false, false);
  ASSERT_NE(face, nullptr);
  auto builder = MakeBuilder();
  DrawList list = TextList('A', 20.0F);
  list.DrawGlyph(GlyphOf('A'), Point{50, 40}, 20, Rgba{1, 1, 1, 1}, face->id);
  builder->SetDrawList(std::move(list), fonts);
  ASSERT_TRUE(builder->BuildOverlay(Target()).ok());
  EXPECT_EQ(builder->AtlasGlyphCount(), 2U);
  builder->SetDrawList(TextList('A', 20.0F));
  ASSERT_TRUE(builder->BuildOverlay(Target()).ok());
  EXPECT_EQ(builder->AtlasGlyphCount(), 1U);
}

TEST_F(OverlayBuilderTest, UsesBundledMissingGlyphWhenAnAttachedOutlineFails) {
  const auto fonts = std::make_shared<const CaptionFonts>(InterAttachment());
  const auto* face = fonts->Match("Inter", false, false);
  ASSERT_NE(face, nullptr);
  auto builder = MakeBuilder();
  DrawList list = TextList('H', 20.0F);
  list.DrawGlyph(std::numeric_limits<std::uint32_t>::max(), Point{50, 40}, 20,
                 Rgba{1, 1, 1, 1}, face->id);
  builder->SetDrawList(std::move(list), fonts);
  for (int frame = 0; frame < 2; ++frame) {
    auto overlay = builder->BuildOverlay(Target());
    ASSERT_TRUE(overlay.ok());
    EXPECT_EQ(overlay->vertices.size(), 12U);
    EXPECT_EQ(builder->AtlasGlyphCount(), 3U);
  }
  EXPECT_TRUE(face->reported_invalid_outline);
}

TEST_F(OverlayBuilderTest, RequiresAFontAndAPositiveAtlas) {
  EXPECT_FALSE(UiOverlayBuilder::Create(nullptr).ok());
  const std::shared_ptr<const FontFace> face =
      *FontFace::Create(EmbeddedFontData());
  EXPECT_FALSE(UiOverlayBuilder::Create(face, 0).ok());
}

TEST_F(OverlayBuilderTest, AFadeKeepsItsColourUntilTheRampAndEndsClear) {
  auto builder = MakeBuilder();
  DrawList list;
  list.DrawFade(FadeCommand{.rect = Rect{10.0F, 10.0F, 100.0F, 60.0F},
                            .colour = Rgba{0.0F, 0.0F, 0.0F, 0.8F},
                            .fade_right = 40.0F,
                            .fade_bottom = 30.0F});
  builder->SetDrawList(list);
  const auto frame = builder->BuildOverlay(Target());
  ASSERT_TRUE(frame.ok());
  EXPECT_EQ(frame->vertices.size(), 7U * 7U * 6U);
  const auto [least, most] = std::ranges::minmax(
      frame->vertices, {}, [](const auto& vertex) { return vertex.alpha; });
  EXPECT_FLOAT_EQ(least.alpha, 0.0F);
  EXPECT_FLOAT_EQ(most.alpha, 0.8F);
  EXPECT_TRUE(penumbra::desktop::ValidateOverlayFrame(*frame, Target()).ok());
}

TEST_F(OverlayBuilderTest, AHaloFadesFromItsCoreAndBlendsEachPixelOnce) {
  auto builder = MakeBuilder();
  DrawList list;
  list.DrawHalo(HaloCommand{.rect = Rect{20.0F, 10.0F, 160.0F, 80.0F},
                            .core = 0.4F,
                            .colour = Rgba{0.0F, 0.0F, 0.0F, 0.72F}});
  builder->SetDrawList(list);
  const auto frame = builder->BuildOverlay(Target());
  ASSERT_TRUE(frame.ok()) << frame.status();
  EXPECT_TRUE(penumbra::desktop::ValidateOverlayFrame(*frame, Target()).ok());
  const auto drawn_at = [&](float x, float y) {
    std::vector<float> alphas;
    for (std::size_t first = 0; first + 2 < frame->vertices.size();
         first += 3) {
      const auto& a = frame->vertices[first];
      const auto& b = frame->vertices[first + 1];
      const auto& c = frame->vertices[first + 2];
      const float area =
          ((b.y - c.y) * (a.x - c.x)) + ((c.x - b.x) * (a.y - c.y));
      if (area == 0) {
        continue;
      }
      const float u =
          (((b.y - c.y) * (x - c.x)) + ((c.x - b.x) * (y - c.y))) / area;
      const float v =
          (((c.y - a.y) * (x - c.x)) + ((a.x - c.x) * (y - c.y))) / area;
      const float w = 1 - u - v;
      if (u >= 0 && v >= 0 && w >= 0) {
        alphas.push_back((u * a.alpha) + (v * b.alpha) + (w * c.alpha));
      }
    }
    return alphas;
  };
  const std::vector<float> core = drawn_at(101.3F, 58.0F);
  ASSERT_EQ(core.size(), 1U);
  EXPECT_NEAR(core.front(), 0.72F, 0.001F);
  const std::vector<float> halfway = drawn_at(101.3F, 78.0F);
  ASSERT_EQ(halfway.size(), 1U);
  EXPECT_NEAR(halfway.front(), 0.36F, 0.001F);
  EXPECT_TRUE(drawn_at(101.3F, 91.0F).empty());
}

TEST_F(OverlayBuilderTest, BuildsOneTrianglePairPerShape) {
  auto builder = MakeBuilder();
  DrawList list;
  list.FillRoundedRect(Rect{10.0F, 10.0F, 50.0F, 20.0F}, 4.0F,
                       Rgba{0.1F, 0.2F, 0.3F, 1.0F});
  list.DrawIcon(Rect{70.0F, 10.0F, 20.0F, 20.0F}, IconId::kPlay,
                Rgba{1.0F, 1.0F, 1.0F, 1.0F});
  builder->SetDrawList(list);
  const auto frame = builder->BuildOverlay(Target());
  ASSERT_TRUE(frame.ok());
  EXPECT_EQ(frame->vertices.size(), 12U);
  ASSERT_EQ(frame->batches.size(), 1U);
  EXPECT_EQ(frame->batches.front().first_vertex, 0U);
  EXPECT_EQ(frame->batches.front().vertex_count, 12U);
  EXPECT_EQ(frame->batches.front().scissor,
            (penumbra::desktop::PixelRect{0, 0, 200, 100}));
  EXPECT_TRUE(penumbra::desktop::ValidateOverlayFrame(*frame, Target()).ok());
}

TEST_F(OverlayBuilderTest, ADrawingWithoutASpareCellIsNotReplacedByItsIcon) {
  const absl::StatusOr<umbra::theme::SvgIcon> drawing =
      umbra::theme::ReadSvgIcon(
          "<svg viewBox=\"0 0 24 24\"><path d=\"M 0 0 L 24 0 L 24 24 "
          "Z\"/></svg>");
  ASSERT_TRUE(drawing.ok());
  const auto shape = std::make_shared<const umbra::theme::SvgIcon>(*drawing);
  const Rect box{70.0F, 10.0F, 20.0F, 20.0F};
  const Rgba white{1.0F, 1.0F, 1.0F, 1.0F};
  DrawList list;
  for (int cell = 1; cell < kAnimationCells; ++cell) {
    list.DrawShape(box, IconId::kPlay, shape, white,
                   ShapeCells{.needed = 1, .stands_in = false});
  }
  list.DrawShape(box, IconId::kPlay, shape, white,
                 ShapeCells{.needed = 2, .stands_in = true});
  list.DrawShape(box, IconId::kPlay, shape, white,
                 ShapeCells{.needed = 0, .stands_in = false});
  list.DrawShape(box, IconId::kPlay, shape, white,
                 ShapeCells{.needed = 1, .stands_in = false});
  list.DrawShape(box, IconId::kPlay, shape, white,
                 ShapeCells{.needed = 1, .stands_in = false});
  auto builder = MakeBuilder();
  builder->SetDrawList(std::move(list));
  const auto frame = builder->BuildOverlay(Target());
  ASSERT_TRUE(frame.ok());
  constexpr std::size_t kVerticesPerQuad = 6;
  EXPECT_EQ(frame->vertices.size(), (kAnimationCells + 1) * kVerticesPerQuad);
}

TEST_F(OverlayBuilderTest, ScalesGeometryByThePixelDensity) {
  auto builder = MakeBuilder();
  DrawList list;
  list.FillRoundedRect(Rect{10.0F, 10.0F, 50.0F, 20.0F}, 4.0F,
                       Rgba{1.0F, 1.0F, 1.0F, 1.0F});
  builder->SetDrawList(list);
  const auto frame = builder->BuildOverlay(Target(2.0F));
  ASSERT_TRUE(frame.ok());
  ASSERT_FALSE(frame->vertices.empty());
  EXPECT_FLOAT_EQ(frame->vertices.front().half_width, 50.0F);
  EXPECT_FLOAT_EQ(frame->vertices.front().half_height, 20.0F);
  EXPECT_FLOAT_EQ(frame->vertices.front().radius, 8.0F);
}

GlassCommand GlassAt(const Rect& rect, float opacity) {
  GlassCommand glass;
  glass.rect = rect;
  glass.opacity = opacity;
  return glass;
}

std::span<const penumbra::desktop::OverlayVertex> LayerOf(
    const penumbra::desktop::OverlayFrame& frame,
    const penumbra::desktop::OverlayVertexRange& layer) {
  return frame.vertices.subspan(layer.first_vertex, layer.vertex_count);
}

void ExpectSameQuad(std::span<const penumbra::desktop::OverlayVertex> actual,
                    std::span<const penumbra::desktop::OverlayVertex> wanted) {
  ASSERT_EQ(actual.size(), wanted.size());
  for (std::size_t index = 0; index < actual.size(); ++index) {
    SCOPED_TRACE(index);
    const penumbra::desktop::OverlayVertex& vertex = actual[index];
    const penumbra::desktop::OverlayVertex& other = wanted[index];
    EXPECT_FLOAT_EQ(vertex.x, other.x);
    EXPECT_FLOAT_EQ(vertex.y, other.y);
    EXPECT_FLOAT_EQ(vertex.red, other.red);
    EXPECT_FLOAT_EQ(vertex.green, other.green);
    EXPECT_FLOAT_EQ(vertex.blue, other.blue);
    EXPECT_FLOAT_EQ(vertex.alpha, other.alpha);
    EXPECT_FLOAT_EQ(vertex.half_width, other.half_width);
    EXPECT_FLOAT_EQ(vertex.half_height, other.half_height);
    EXPECT_FLOAT_EQ(vertex.radius, other.radius);
    EXPECT_FLOAT_EQ(vertex.local_x, other.local_x);
    EXPECT_FLOAT_EQ(vertex.local_y, other.local_y);
    EXPECT_FLOAT_EQ(vertex.kind, other.kind);
  }
}

TEST_F(OverlayBuilderTest, PlacesGlassInTargetPixels) {
  auto builder = MakeBuilder();
  GlassCommand surface = GlassAt(Rect{10.0F, 20.0F, 40.0F, 10.0F}, 0.5F);
  surface.blur_radius = 5.0F;
  surface.tint = Rgba{1, 0, 0, 0.25F};
  surface.fallback = Rgba{0, 1, 0, 1};
  DrawList list;
  list.DrawGlass(surface);
  list.DrawGlass(GlassAt(Rect{300.0F, 0.0F, 10.0F, 10.0F}, 1.0F));
  builder->SetDrawList(list);
  const auto frame = builder->BuildOverlay(Target(2.0F));
  ASSERT_TRUE(frame.ok());
  ASSERT_EQ(frame->glass.size(), 1U);
  const penumbra::desktop::OverlayGlass& glass = frame->glass.front();
  EXPECT_EQ(glass.box, (penumbra::desktop::PixelRect{20, 40, 80, 20}));
  EXPECT_EQ(glass.scissor, (penumbra::desktop::PixelRect{0, 0, 200, 100}));
  EXPECT_FLOAT_EQ(glass.filter.blur_percent, 50.0F);
  EXPECT_FLOAT_EQ(glass.opacity, 0.5F);
  EXPECT_TRUE(frame->batches.empty());

  const auto backdrop = LayerOf(*frame, glass.backdrop);
  ASSERT_EQ(backdrop.size(), 6U);
  for (const penumbra::desktop::OverlayVertex& vertex : backdrop) {
    EXPECT_FLOAT_EQ(vertex.kind, 3.0F);
    EXPECT_FLOAT_EQ(vertex.alpha, 1.0F);
    EXPECT_TRUE(vertex.x == 20.0F || vertex.x == 100.0F) << vertex.x;
    EXPECT_TRUE(vertex.y == 40.0F || vertex.y == 60.0F) << vertex.y;
    EXPECT_FLOAT_EQ(vertex.u, vertex.x == 20.0F ? 0.0F : 1.0F);
    EXPECT_FLOAT_EQ(vertex.v, vertex.y == 40.0F ? 0.0F : 1.0F);
  }
  const auto tint = LayerOf(*frame, glass.tint);
  ASSERT_EQ(tint.size(), 6U);
  EXPECT_FLOAT_EQ(tint.front().red, 1.0F);
  EXPECT_FLOAT_EQ(tint.front().alpha, 0.125F);
  const auto fallback = LayerOf(*frame, glass.fallback);
  ASSERT_EQ(fallback.size(), 6U);
  EXPECT_FLOAT_EQ(fallback.front().green, 1.0F);
  EXPECT_FLOAT_EQ(fallback.front().alpha, 0.5F);
  EXPECT_TRUE(
      penumbra::desktop::ValidateOverlayFrame(*frame, Target(2.0F)).ok());
}

TEST_F(OverlayBuilderTest, AGlassSurfaceWithoutATintDrawsNoTintLayer) {
  auto builder = MakeBuilder();
  GlassCommand surface = GlassAt(Rect{10.0F, 20.0F, 40.0F, 10.0F}, 1.0F);
  surface.fallback = Rgba{0, 1, 0, 1};
  DrawList list;
  list.DrawGlass(surface);
  builder->SetDrawList(list);
  const auto frame = builder->BuildOverlay(Target());
  ASSERT_TRUE(frame.ok());
  ASSERT_EQ(frame->glass.size(), 1U);
  EXPECT_TRUE(frame->glass.front().tint.Empty());
  EXPECT_EQ(frame->glass.front().backdrop.vertex_count, 6U);
  EXPECT_EQ(frame->glass.front().fallback.vertex_count, 6U);
  EXPECT_TRUE(penumbra::desktop::ValidateOverlayFrame(*frame, Target()).ok());
}

TEST_F(OverlayBuilderTest, MovesAndFadesGlassWithItsRegion) {
  auto builder = MakeBuilder();
  DrawList list;
  list.PushMotion(Affine{.a = 1, .b = 0, .c = 0, .d = 1, .e = 5, .f = 10},
                  0.5F);
  GlassCommand surface = GlassAt(Rect{10.0F, 10.0F, 40.0F, 20.0F}, 0.5F);
  surface.fallback = Rgba{0, 1, 0, 1};
  list.DrawGlass(surface);
  list.PopMotion();
  builder->SetDrawList(list);
  const auto frame = builder->BuildOverlay(Target(2.0F));
  ASSERT_TRUE(frame.ok());
  ASSERT_EQ(frame->glass.size(), 1U);
  EXPECT_EQ(frame->glass.front().box,
            (penumbra::desktop::PixelRect{30, 40, 80, 40}));
  EXPECT_FLOAT_EQ(frame->glass.front().opacity, 0.25F);
  const auto fallback = LayerOf(*frame, frame->glass.front().fallback);
  ASSERT_EQ(fallback.size(), 6U);
  EXPECT_FLOAT_EQ(fallback.front().alpha, 0.25F);
}

TEST_F(OverlayBuilderTest, TurnsGlassWithItsRegionInsteadOfItsBounds) {
  const float turn = std::numbers::pi_v<float> / 4.0F;
  const Affine turned{.a = std::cos(turn),
                      .b = std::sin(turn),
                      .c = -std::sin(turn),
                      .d = std::cos(turn),
                      .e = 60.0F,
                      .f = 0.0F};
  const Rect rect{20.0F, 10.0F, 40.0F, 20.0F};
  auto builder = MakeBuilder();
  DrawList list;
  list.PushMotion(turned, 1.0F);
  GlassCommand surface = GlassAt(rect, 1.0F);
  surface.fallback = Rgba{0, 1, 0, 1};
  list.DrawGlass(surface);
  list.PopMotion();
  builder->SetDrawList(list);
  const auto frame = builder->BuildOverlay(Target());
  ASSERT_TRUE(frame.ok());
  ASSERT_EQ(frame->glass.size(), 1U);
  const penumbra::desktop::OverlayGlass& glass = frame->glass.front();
  const std::array<Point, 4> corners = {
      turned.Apply(Point{rect.x, rect.y}),
      turned.Apply(Point{rect.Right(), rect.y}),
      turned.Apply(Point{rect.x, rect.Bottom()}),
      turned.Apply(Point{rect.Right(), rect.Bottom()})};
  float left = corners[0].x;
  float top = corners[0].y;
  float right = left;
  float bottom = top;
  for (const Point& corner : corners) {
    left = std::min(left, corner.x);
    top = std::min(top, corner.y);
    right = std::max(right, corner.x);
    bottom = std::max(bottom, corner.y);
  }
  EXPECT_EQ(glass.box.x, std::lround(left));
  EXPECT_EQ(glass.box.y, std::lround(top));
  EXPECT_EQ(glass.box.x + glass.box.width, std::lround(right));
  EXPECT_EQ(glass.box.y + glass.box.height, std::lround(bottom));

  const auto backdrop = LayerOf(*frame, glass.backdrop);
  ASSERT_EQ(backdrop.size(), 6U);
  constexpr std::array<std::size_t, 6> kCornerOf = {0, 1, 2, 1, 3, 2};
  for (std::size_t index = 0; index < backdrop.size(); ++index) {
    SCOPED_TRACE(index);
    const penumbra::desktop::OverlayVertex& vertex = backdrop[index];
    const Point& corner = corners.at(kCornerOf.at(index));
    EXPECT_NEAR(vertex.x, corner.x, 1e-3F);
    EXPECT_NEAR(vertex.y, corner.y, 1e-3F);
    EXPECT_NEAR(vertex.u,
                (corner.x - static_cast<float>(glass.box.x)) /
                    static_cast<float>(glass.box.width),
                1e-4F);
    EXPECT_NEAR(vertex.v,
                (corner.y - static_cast<float>(glass.box.y)) /
                    static_cast<float>(glass.box.height),
                1e-4F);
  }
  EXPECT_LT(rect.width * rect.height,
            static_cast<float>(glass.box.width * glass.box.height));
  EXPECT_TRUE(penumbra::desktop::ValidateOverlayFrame(*frame, Target()).ok());
}

TEST_F(OverlayBuilderTest, TheGlassFallbackIsTheBoxThatASolidSurfaceFills) {
  const float turn = std::numbers::pi_v<float> / 6.0F;
  const Affine turned{.a = std::cos(turn),
                      .b = std::sin(turn),
                      .c = -std::sin(turn),
                      .d = std::cos(turn),
                      .e = 40.0F,
                      .f = 5.0F};
  const Rect rect{20.0F, 10.0F, 40.0F, 20.0F};
  const Rgba fallback{1.2F, -0.1F, 0.3F, 0.8F};
  constexpr float kChromeAlpha = 0.5F;
  constexpr float kMotionOpacity = 0.75F;

  auto glass_builder = MakeBuilder();
  DrawList glass_list;
  glass_list.PushMotion(turned, kMotionOpacity);
  GlassCommand surface = GlassAt(rect, kChromeAlpha);
  surface.fallback = fallback;
  glass_list.DrawGlass(surface);
  glass_list.PopMotion();
  glass_builder->SetDrawList(glass_list);
  const auto glass_frame = glass_builder->BuildOverlay(Target(2.0F));
  ASSERT_TRUE(glass_frame.ok());
  ASSERT_EQ(glass_frame->glass.size(), 1U);

  auto solid_builder = MakeBuilder();
  DrawList solid_list;
  solid_list.PushMotion(turned, kMotionOpacity);
  solid_list.FillRoundedRect(rect, 0, Scaled(fallback, kChromeAlpha));
  solid_list.PopMotion();
  solid_builder->SetDrawList(solid_list);
  const auto solid_frame = solid_builder->BuildOverlay(Target(2.0F));
  ASSERT_TRUE(solid_frame.ok());
  ASSERT_EQ(solid_frame->batches.size(), 1U);

  const auto layer = LayerOf(*glass_frame, glass_frame->glass.front().fallback);
  EXPECT_FLOAT_EQ(layer.front().red, 1.2F);
  EXPECT_FLOAT_EQ(layer.front().green, -0.1F);
  ExpectSameQuad(layer, solid_frame->vertices.subspan(
                            solid_frame->batches.front().first_vertex,
                            solid_frame->batches.front().vertex_count));
}

TEST_F(OverlayBuilderTest, KeepsGlassLayersOutOfTheBatchesAroundThem) {
  const Rgba white{1.0F, 1.0F, 1.0F, 1.0F};
  auto builder = MakeBuilder();
  DrawList list;
  list.FillRoundedRect(Rect{0.0F, 0.0F, 10.0F, 10.0F}, 0, white);
  GlassCommand surface = GlassAt(Rect{10.0F, 20.0F, 40.0F, 10.0F}, 1.0F);
  surface.tint = Rgba{1, 0, 0, 0.25F};
  surface.fallback = Rgba{0, 1, 0, 1};
  list.DrawGlass(surface);
  list.FillRoundedRect(Rect{50.0F, 50.0F, 10.0F, 10.0F}, 0, white);
  builder->SetDrawList(list);
  const auto frame = builder->BuildOverlay(Target());
  ASSERT_TRUE(frame.ok());
  ASSERT_EQ(frame->glass.size(), 1U);
  ASSERT_EQ(frame->batches.size(), 2U);
  const penumbra::desktop::OverlayGlass& glass = frame->glass.front();
  EXPECT_EQ(frame->batches[0].first_vertex, 0U);
  EXPECT_EQ(frame->batches[0].vertex_count, 6U);
  EXPECT_EQ(glass.backdrop.first_vertex, 6U);
  EXPECT_EQ(glass.tint.first_vertex, 12U);
  EXPECT_EQ(glass.fallback.first_vertex, 18U);
  EXPECT_EQ(frame->batches[1].first_vertex, 24U);
  EXPECT_EQ(frame->batches[1].vertex_count, 6U);
  EXPECT_TRUE(penumbra::desktop::ValidateOverlayFrame(*frame, Target()).ok());
}

TEST_F(OverlayBuilderTest, ClipsGlassLayersToTheClipTheyWereDrawnIn) {
  auto builder = MakeBuilder();
  DrawList list;
  list.PushClip(Rect{0.0F, 0.0F, 30.0F, 100.0F});
  GlassCommand surface = GlassAt(Rect{10.0F, 20.0F, 40.0F, 10.0F}, 1.0F);
  surface.fallback = Rgba{0, 1, 0, 1};
  list.DrawGlass(surface);
  list.DrawGlass(GlassAt(Rect{40.0F, 20.0F, 40.0F, 10.0F}, 1.0F));
  list.PopClip();
  builder->SetDrawList(list);
  const auto frame = builder->BuildOverlay(Target());
  ASSERT_TRUE(frame.ok());
  ASSERT_EQ(frame->glass.size(), 1U);
  EXPECT_EQ(frame->glass.front().box,
            (penumbra::desktop::PixelRect{10, 20, 40, 10}));
  EXPECT_EQ(frame->glass.front().scissor,
            (penumbra::desktop::PixelRect{0, 0, 30, 100}));
}

TEST_F(OverlayBuilderTest, SplitsBatchesAtClipsAndDropsEmptyOnes) {
  auto builder = MakeBuilder();
  const Rgba white{1.0F, 1.0F, 1.0F, 1.0F};
  const Rect box{10.0F, 10.0F, 30.0F, 30.0F};
  DrawList list;
  list.FillRoundedRect(box, 2.0F, white);
  list.PushClip(Rect{20.0F, 20.0F, 40.0F, 40.0F});
  list.FillRoundedRect(box, 2.0F, white);
  list.PopClip();
  list.PushClip(Rect{500.0F, 500.0F, 40.0F, 40.0F});
  list.FillRoundedRect(box, 2.0F, white);
  list.PopClip();
  builder->SetDrawList(list);
  const auto frame = builder->BuildOverlay(Target());
  ASSERT_TRUE(frame.ok());
  ASSERT_EQ(frame->batches.size(), 2U);
  EXPECT_EQ(frame->batches[1].scissor,
            (penumbra::desktop::PixelRect{20, 20, 40, 40}));
  EXPECT_EQ(frame->batches[1].first_vertex, 6U);
  EXPECT_EQ(frame->vertices.size(), 12U);
  EXPECT_TRUE(penumbra::desktop::ValidateOverlayFrame(*frame, Target()).ok());
}

TEST_F(OverlayBuilderTest, SendsBothAtlasesWholeOnTheFirstFrame) {
  auto builder = MakeBuilder(256);
  builder->SetDrawList(TextList('H', 16.0F));
  const auto frame = builder->BuildOverlay(Target());
  ASSERT_TRUE(frame.ok());
  ASSERT_EQ(frame->atlas_updates.size(), 2U);
  const auto* icons = Find(*frame, penumbra::desktop::OverlayAtlas::kIcons);
  const auto* glyphs = Find(*frame, penumbra::desktop::OverlayAtlas::kGlyphs);
  ASSERT_NE(icons, nullptr);
  ASSERT_NE(glyphs, nullptr);
  EXPECT_GT(icons->atlas_size.width, 0);
  EXPECT_GT(icons->atlas_size.height, 0);
  EXPECT_EQ(icons->region.width, icons->atlas_size.width);
  EXPECT_EQ(icons->region.height, icons->atlas_size.height);
  EXPECT_EQ(icons->coverage.size(),
            static_cast<std::size_t>(icons->atlas_size.width) *
                static_cast<std::size_t>(icons->atlas_size.height));
  EXPECT_EQ(glyphs->atlas_size.width, 256);
  EXPECT_EQ(glyphs->region.width, 256);
  EXPECT_EQ(glyphs->region.height, 256);
  EXPECT_EQ(glyphs->coverage.size(), 256U * 256U);
  EXPECT_TRUE(penumbra::desktop::ValidateOverlayFrame(*frame, Target()).ok());
}

TEST_F(OverlayBuilderTest, SendsOnlyTheDirtyRectangleAfterwards) {
  auto builder = MakeBuilder(256);
  builder->SetDrawList(TextList('H', 16.0F));
  ASSERT_TRUE(builder->BuildOverlay(Target()).ok());
  const auto unchanged = builder->BuildOverlay(Target());
  ASSERT_TRUE(unchanged.ok());
  EXPECT_TRUE(unchanged->atlas_updates.empty());
  builder->SetDrawList(TextList('W', 16.0F));
  const auto frame = builder->BuildOverlay(Target());
  ASSERT_TRUE(frame.ok());
  ASSERT_EQ(frame->atlas_updates.size(), 1U);
  const penumbra::desktop::OverlayAtlasUpdate& update =
      frame->atlas_updates.front();
  EXPECT_EQ(update.atlas, penumbra::desktop::OverlayAtlas::kGlyphs);
  EXPECT_LT(update.region.width, 256);
  EXPECT_GT(update.region.width, 0);
  EXPECT_GT(update.region.x, 0);
  EXPECT_EQ(
      update.coverage.size(),
      static_cast<std::size_t>(update.region.width) * update.region.height);
  EXPECT_TRUE(penumbra::desktop::ValidateOverlayFrame(*frame, Target()).ok());
  const auto repeated = builder->BuildOverlay(Target());
  ASSERT_TRUE(repeated.ok());
  EXPECT_TRUE(repeated->atlas_updates.empty());
}

TEST_F(OverlayBuilderTest, ResendsTheIconAtlasWhenTheDensityChanges) {
  auto builder = MakeBuilder(256);
  builder->SetDrawList(TextList('H', 16.0F));
  const auto first = builder->BuildOverlay(Target(1.0F));
  ASSERT_TRUE(first.ok());
  const auto* one = Find(*first, penumbra::desktop::OverlayAtlas::kIcons);
  ASSERT_NE(one, nullptr);
  const int one_width = one->atlas_size.width;
  const auto same = builder->BuildOverlay(Target(1.0F));
  ASSERT_TRUE(same.ok());
  EXPECT_EQ(Find(*same, penumbra::desktop::OverlayAtlas::kIcons), nullptr);
  const auto sharper = builder->BuildOverlay(Target(3.0F));
  ASSERT_TRUE(sharper.ok());
  const auto* three = Find(*sharper, penumbra::desktop::OverlayAtlas::kIcons);
  ASSERT_NE(three, nullptr);
  EXPECT_GT(three->atlas_size.width, one_width);
  EXPECT_EQ(three->region.width, three->atlas_size.width);
  EXPECT_EQ(three->region.height, three->atlas_size.height);
  EXPECT_TRUE(
      penumbra::desktop::ValidateOverlayFrame(*sharper, Target(3.0F)).ok());
}

TEST_F(OverlayBuilderTest, RedrawingOneIconSendsOnlyItsCell) {
  auto builder = MakeBuilder(256);
  builder->SetDrawList(TextList('H', 16.0F));
  ASSERT_TRUE(builder->BuildOverlay(Target()).ok());
  const absl::StatusOr<umbra::theme::SvgIcon> square =
      umbra::theme::ReadSvgIcon(
          "<svg viewBox=\"0 0 24 24\"><path d=\"M 0 0 L 24 0 L 24 24 L 0 24 "
          "Z\"/></svg>");
  ASSERT_TRUE(square.ok());
  ASSERT_TRUE(builder->RedrawIcon(IconId::kSeek, *square).ok());
  const auto frame = builder->BuildOverlay(Target());
  ASSERT_TRUE(frame.ok());
  const auto* update = Find(*frame, penumbra::desktop::OverlayAtlas::kIcons);
  ASSERT_NE(update, nullptr);
  EXPECT_LT(update->region.width, update->atlas_size.width);
  EXPECT_GT(update->region.width, 0);
  EXPECT_EQ(update->coverage.size(),
            static_cast<std::size_t>(update->region.width) *
                static_cast<std::size_t>(update->region.height));
  EXPECT_EQ(
      update->coverage[(static_cast<std::size_t>(update->region.height / 2) *
                        static_cast<std::size_t>(update->region.width)) +
                       static_cast<std::size_t>(update->region.width / 2)],
      255);
  EXPECT_TRUE(penumbra::desktop::ValidateOverlayFrame(*frame, Target()).ok());
  const auto repeated = builder->BuildOverlay(Target());
  ASSERT_TRUE(repeated.ok());
  EXPECT_EQ(Find(*repeated, penumbra::desktop::OverlayAtlas::kIcons), nullptr);
  const auto denser = builder->BuildOverlay(Target(2.0F));
  ASSERT_TRUE(denser.ok());
  const auto* rebuilt = Find(*denser, penumbra::desktop::OverlayAtlas::kIcons);
  ASSERT_NE(rebuilt, nullptr);
  EXPECT_EQ(rebuilt->region.width, rebuilt->atlas_size.width);
}

TEST_F(OverlayBuilderTest, ActivatingAThemeResendsTheWholeIconAtlas) {
  auto builder = MakeBuilder(256);
  builder->SetDrawList(TextList('H', 16.0F));
  ASSERT_TRUE(builder->BuildOverlay(Target()).ok());
  absl::StatusOr<std::shared_ptr<const IconSet>> defaults = DefaultIconSet();
  ASSERT_TRUE(defaults.ok());
  IconSet incomplete(**defaults);
  incomplete.erase("pause");
  EXPECT_FALSE(builder->SetIcons(incomplete).ok());
  const auto kept = builder->BuildOverlay(Target());
  ASSERT_TRUE(kept.ok());
  EXPECT_EQ(Find(*kept, penumbra::desktop::OverlayAtlas::kIcons), nullptr);
  ASSERT_TRUE(builder->SetIcons(IconSet(**defaults)).ok());
  const auto frame = builder->BuildOverlay(Target());
  ASSERT_TRUE(frame.ok());
  const auto* update = Find(*frame, penumbra::desktop::OverlayAtlas::kIcons);
  ASSERT_NE(update, nullptr);
  EXPECT_EQ(update->region.width, update->atlas_size.width);
  EXPECT_EQ(update->region.height, update->atlas_size.height);
}

TEST_F(OverlayBuilderTest, ResendsWhatADiscardedFrameCarried) {
  auto builder = MakeBuilder(256);
  const auto bitmap = std::make_shared<umbra::player::BitmapCue>();
  bitmap->width = 1;
  bitmap->height = 1;
  bitmap->rgba = {1, 2, 3, 255};
  DrawList list = TextList('H', 16.0F);
  list.DrawImage(Rect{0, 0, 10, 10}, bitmap);
  builder->SetDrawList(list);
  const auto rejected = builder->BuildOverlay(Target());
  ASSERT_TRUE(rejected.ok());
  ASSERT_EQ(rejected->image_updates.size(), 1U);
  const std::uint64_t id = rejected->image_updates.front().id;
  builder->DiscardOverlay();
  const auto retried = builder->BuildOverlay(Target());
  ASSERT_TRUE(retried.ok());
  EXPECT_EQ(retried->atlas_updates.size(), 2U);
  ASSERT_EQ(retried->image_updates.size(), 1U);
  EXPECT_EQ(retried->image_updates.front().id, id);
  builder->SetDrawList(DrawList());
  ASSERT_TRUE(builder->BuildOverlay(Target()).ok());
  builder->DiscardOverlay();
  const auto released = builder->BuildOverlay(Target());
  ASSERT_TRUE(released.ok());
  ASSERT_EQ(released->released_images.size(), 1U);
  EXPECT_EQ(released->released_images.front(), id);
  const auto settled = builder->BuildOverlay(Target());
  ASSERT_TRUE(settled.ok());
  EXPECT_TRUE(settled->released_images.empty());
}

TEST_F(OverlayBuilderTest, CopiesTheDirtyRegionRowByRow) {
  auto builder = MakeBuilder(256);
  builder->SetDrawList(TextList('H', 16.0F));
  ASSERT_TRUE(builder->BuildOverlay(Target()).ok());
  GlyphAtlas reference(256);
  const std::unique_ptr<FontFace> face = *FontFace::Create(EmbeddedFontData());
  ASSERT_TRUE(reference.Lookup(*face, GlyphOf('H'), 16.0F).ok());
  ASSERT_TRUE(reference.Lookup(*face, GlyphOf('W'), 16.0F).ok());
  builder->SetDrawList(TextList('W', 16.0F));
  const auto frame = builder->BuildOverlay(Target());
  ASSERT_TRUE(frame.ok());
  const penumbra::desktop::OverlayAtlasUpdate& update =
      frame->atlas_updates.front();
  for (int row = 0; row < update.region.height; ++row) {
    for (int column = 0; column < update.region.width; ++column) {
      const std::size_t source =
          (static_cast<std::size_t>(update.region.y + row) * 256) +
          static_cast<std::size_t>(update.region.x + column);
      const std::size_t packed =
          (static_cast<std::size_t>(row) * update.region.width) +
          static_cast<std::size_t>(column);
      ASSERT_EQ(update.coverage[packed], reference.Pixels().at(source));
    }
  }
}

TEST_F(OverlayBuilderTest, ResendsTheWholeGlyphAtlasAfterAReset) {
  auto builder = MakeBuilder(32);
  builder->SetDrawList(TextList('H', 20.0F));
  ASSERT_TRUE(builder->BuildOverlay(Target()).ok());
  ASSERT_EQ(builder->AtlasGlyphCount(), 1U);
  builder->SetDrawList(TextList('W', 28.0F));
  const auto frame = builder->BuildOverlay(Target());
  ASSERT_TRUE(frame.ok());
  EXPECT_EQ(builder->AtlasGlyphCount(), 1U);
  EXPECT_EQ(frame->vertices.size(), 6U);
  const auto* glyphs = Find(*frame, penumbra::desktop::OverlayAtlas::kGlyphs);
  ASSERT_NE(glyphs, nullptr);
  EXPECT_EQ(glyphs->region.x, 0);
  EXPECT_EQ(glyphs->region.y, 0);
  EXPECT_EQ(glyphs->region.width, 32);
  EXPECT_EQ(glyphs->region.height, 32);
  EXPECT_EQ(Find(*frame, penumbra::desktop::OverlayAtlas::kIcons), nullptr);
  EXPECT_TRUE(penumbra::desktop::ValidateOverlayFrame(*frame, Target()).ok());
}

TEST_F(OverlayBuilderTest, UploadsABitmapOnceAndPremultipliesItsAlpha) {
  auto builder = MakeBuilder();
  auto bitmap = std::make_shared<umbra::player::BitmapCue>();
  bitmap->width = 2;
  bitmap->height = 1;
  bitmap->rgba = {200, 100, 50, 128, 10, 20, 30, 0};
  DrawList list;
  list.DrawImage(Rect{10, 10, 40, 20}, bitmap, 0.5F);
  builder->SetDrawList(list);
  const auto first = builder->BuildOverlay(Target());
  ASSERT_TRUE(first.ok());
  ASSERT_EQ(first->image_updates.size(), 1U);
  const auto& update = first->image_updates.front();
  EXPECT_EQ(update.size.width, 2);
  EXPECT_EQ(update.size.height, 1);
  ASSERT_EQ(update.rgba.size(), 8U);
  EXPECT_EQ(update.rgba[0], 100);
  EXPECT_EQ(update.rgba[1], 50);
  EXPECT_EQ(update.rgba[2], 25);
  EXPECT_EQ(update.rgba[3], 128);
  EXPECT_EQ(update.rgba[4], 0);
  EXPECT_EQ(update.rgba[7], 0);
  ASSERT_EQ(first->batches.size(), 1U);
  EXPECT_EQ(first->batches[0].image, update.id);
  EXPECT_EQ(first->vertices.size(), 6U);
  EXPECT_FLOAT_EQ(first->vertices[0].kind, 3.0F);
  EXPECT_FLOAT_EQ(first->vertices[0].alpha, 0.5F);
  EXPECT_FLOAT_EQ(first->vertices[0].x, 10.0F);
  EXPECT_FLOAT_EQ(first->vertices[5].y, 30.0F);
  EXPECT_TRUE(penumbra::desktop::ValidateOverlayFrame(*first, Target()).ok());
  EXPECT_EQ(builder->ResidentImageCount(), 1U);
  const std::uint64_t id = update.id;
  const auto second = builder->BuildOverlay(Target());
  ASSERT_TRUE(second.ok());
  EXPECT_TRUE(second->image_updates.empty());
  EXPECT_TRUE(second->released_images.empty());
  ASSERT_EQ(second->batches.size(), 1U);
  EXPECT_EQ(second->batches[0].image, id);
  EXPECT_EQ(Find(*second, penumbra::desktop::OverlayAtlas::kGlyphs), nullptr);
}

TEST_F(OverlayBuilderTest, ReleasesABitmapWhenItLeavesTheDrawList) {
  auto builder = MakeBuilder();
  auto bitmap = std::make_shared<umbra::player::BitmapCue>();
  bitmap->width = 1;
  bitmap->height = 1;
  bitmap->rgba = {1, 2, 3, 255};
  DrawList list;
  list.DrawImage(Rect{0, 0, 10, 10}, bitmap);
  builder->SetDrawList(list);
  const auto shown = builder->BuildOverlay(Target());
  ASSERT_TRUE(shown.ok());
  const std::uint64_t id = shown->image_updates.front().id;
  builder->SetDrawList(DrawList());
  const auto hidden = builder->BuildOverlay(Target());
  ASSERT_TRUE(hidden.ok());
  ASSERT_EQ(hidden->released_images.size(), 1U);
  EXPECT_EQ(hidden->released_images.front(), id);
  EXPECT_TRUE(hidden->image_updates.empty());
  EXPECT_EQ(builder->ResidentImageCount(), 0U);
  builder->SetDrawList(list);
  const auto again = builder->BuildOverlay(Target());
  ASSERT_TRUE(again.ok());
  ASSERT_EQ(again->image_updates.size(), 1U);
  EXPECT_NE(again->image_updates.front().id, id);
}

TEST_F(OverlayBuilderTest, SplitsBatchesWhereTheBoundImageChanges) {
  auto builder = MakeBuilder();
  auto first = std::make_shared<umbra::player::BitmapCue>();
  first->width = 1;
  first->height = 1;
  first->rgba = {255, 255, 255, 255};
  auto second = std::make_shared<umbra::player::BitmapCue>(*first);
  DrawList list;
  list.FillRoundedRect(Rect{0, 0, 20, 20}, 0, Rgba{1, 0, 0, 1});
  list.DrawImage(Rect{0, 0, 10, 10}, first);
  list.DrawImage(Rect{20, 0, 10, 10}, first);
  list.DrawImage(Rect{40, 0, 10, 10}, second);
  list.FillRoundedRect(Rect{0, 40, 20, 20}, 0, Rgba{0, 1, 0, 1});
  builder->SetDrawList(std::move(list));
  const auto frame = builder->BuildOverlay(Target());
  ASSERT_TRUE(frame.ok());
  ASSERT_EQ(frame->batches.size(), 4U);
  EXPECT_EQ(frame->batches[0].image, 0U);
  EXPECT_NE(frame->batches[1].image, 0U);
  EXPECT_EQ(frame->batches[1].vertex_count, 12U);
  EXPECT_NE(frame->batches[2].image, 0U);
  EXPECT_NE(frame->batches[2].image, frame->batches[1].image);
  EXPECT_EQ(frame->batches[3].image, 0U);
  EXPECT_EQ(frame->image_updates.size(), 2U);
  EXPECT_TRUE(penumbra::desktop::ValidateOverlayFrame(*frame, Target()).ok());
}

TEST_F(OverlayBuilderTest, IgnoresBitmapsThatDoNotMatchTheirSize) {
  auto builder = MakeBuilder();
  auto broken = std::make_shared<umbra::player::BitmapCue>();
  broken->width = 4;
  broken->height = 4;
  broken->rgba.assign(8, 0);
  DrawList list;
  list.DrawImage(Rect{0, 0, 10, 10}, broken);
  list.DrawImage(Rect{0, 0, 10, 10}, nullptr);
  builder->SetDrawList(std::move(list));
  const auto frame = builder->BuildOverlay(Target());
  ASSERT_TRUE(frame.ok());
  EXPECT_TRUE(frame->vertices.empty());
  EXPECT_TRUE(frame->image_updates.empty());
  EXPECT_EQ(builder->ResidentImageCount(), 0U);
}

TEST_F(OverlayBuilderTest, CallsTheHookBeforeEachBuild) {
  auto builder = MakeBuilder();
  int calls = 0;
  penumbra::desktop::OverlayGamut seen = penumbra::desktop::OverlayGamut::kSrgb;
  builder->SetBeforeBuild(
      [&calls, &seen,
       &builder](const penumbra::desktop::OverlayTargetInfo& target) {
        ++calls;
        seen = target.gamut;
        builder->SetDrawList(TextList('H', 16.0F));
      });
  penumbra::desktop::OverlayTargetInfo wide = Target();
  wide.gamut = penumbra::desktop::OverlayGamut::kDisplayP3;
  const auto frame = builder->BuildOverlay(wide);
  ASSERT_TRUE(frame.ok());
  EXPECT_EQ(calls, 1);
  EXPECT_EQ(seen, penumbra::desktop::OverlayGamut::kDisplayP3);
  EXPECT_EQ(frame->vertices.size(), 6U);
  builder->SetBeforeBuild({});
}

TEST(SkipPlacementTest, ANarrowPlayerCentresItAboveTheCaptions) {
  SkipSurroundings around{.viewport = {260, 146},
                          .backwards = false,
                          .upright = false,
                          .edge = false,
                          .disc = false,
                          .play_size = 0,
                          .play_centre = 0.5F,
                          .caption_rest = 58,
                          .clear_bottom = 99,
                          .statistics = false};
  const std::optional<SkipSpot> narrow = PlaceSkip(around);
  ASSERT_TRUE(narrow.has_value());
  EXPECT_FLOAT_EQ(narrow->centre.x, 208);
  EXPECT_FLOAT_EQ(narrow->centre.y, 37);
  EXPECT_FLOAT_EQ(narrow->size, 40);

  around.viewport = {260, 462};
  around.upright = true;
  around.clear_bottom = 400;
  const std::optional<SkipSpot> upright = PlaceSkip(around);
  ASSERT_TRUE(upright.has_value());
  EXPECT_FLOAT_EQ(upright->centre.y, 231);
  EXPECT_FLOAT_EQ(upright->size, 72);
}

}
}
