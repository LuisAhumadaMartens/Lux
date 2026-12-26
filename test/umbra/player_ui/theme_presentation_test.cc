#include "umbra/player_ui/theme_presentation.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "gtest/gtest.h"
#include "manifest_test_support.h"
#include "penumbra/interface/port_types.h"
#include "player_fixture.h"
#include "theme_test_support.h"
#include "umbra/base/json.h"
#include "umbra/player/video_fill.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/compiled.h"
#include "umbra/theme/compiler.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/projection.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/theme_files.h"

namespace umbra::player_ui {
namespace {

using theme::manifest_testing::Edit;
using theme::manifest_testing::FilesFor;
using theme::manifest_testing::Parse;
using theme::manifest_testing::ReadText;
using theme::manifest_testing::Serialise;
using theme::testing_support::Describe;

class ThemePresentationTest : public player::test::PlayerFixture {
 protected:
  [[nodiscard]] std::unique_ptr<theme::ThemeResolver> Resolver() {
    base::JsonValue manifest = Parse(
        ReadText(absl::StrCat(LUX_THEME_FIXTURES, "/harbour.theme.json")));
    Edit(manifest, "set", "/filters/wash",
         Parse(R"([{"op":"tint","color":"{color.focus.ring}","amount":0.5}])"));
    const std::map<std::string, std::string> colours = {
        {"color.surface.base", "\"#101010\""},
        {"color.surface.elevated", "\"#1c1c1c\""},
        {"color.text.primary", "\"#ffffff\""},
        {"color.text.secondary", "\"#d0d0d0\""},
        {"color.control.background", "\"#202020\""},
        {"color.control.foreground", "\"#ffffff\""},
        {"color.control.hover", "\"#303030\""},
        {"color.control.pressed", "\"#101010\""},
        {"color.control.disabled", "\"#404040\""},
        {"color.text.disabled", "\"#808080\""},
        {"color.focus.ring",
         R"({"colorSpace":"display-p3","components":[0.2,1,0.2]})"}};
    std::unique_ptr<theme::ThemeResolver> resolver =
        theme::ThemeResolver::Create(
            FilesFor(Serialise(manifest), theme::EmbeddedContract(), colours),
            theme::EmbeddedContract(), diagnostics_);
    EXPECT_NE(resolver, nullptr) << Describe(diagnostics_);
    return resolver;
  }

  [[nodiscard]] std::unique_ptr<theme::ThemeFeed> Compiled(
      theme::Palette palette) {
    const std::unique_ptr<theme::ThemeResolver> resolver = Resolver();
    const std::optional<std::string> data =
        theme::CompileTheme(*resolver, diagnostics_);
    if (!data.has_value()) {
      ADD_FAILURE() << Describe(diagnostics_);
      return nullptr;
    }
    std::optional<theme::CompiledTheme> compiled = theme::ReadCompiledTheme(
        {reinterpret_cast<const std::uint8_t*>(data->data()), data->size()});
    if (!compiled.has_value()) {
      ADD_FAILURE() << "the compiled theme cannot be read";
      return nullptr;
    }
    return theme::OpenCompiledTheme(*std::move(compiled), {}, palette,
                                    diagnostics_);
  }

  [[nodiscard]] penumbra::VideoFill Fill(const theme::ThemeFeed& feed) {
    Do([&] {
      player::internal::SetThemePaint(*player_, {});
      ShareThemePresentation(*player_, feed, feed.DefaultContexts());
    });
    return Fake()->DisplayUpdates().back().fill;
  }

  std::vector<theme::Diagnostic> diagnostics_;
};

TEST_F(ThemePresentationTest, BothFeedsFillTheVideoAlikeUnderAWidePalette) {
  Create();
  SetSrc("https://example.test/a.mp4");
  Open();
  ASSERT_NE(Fake(), nullptr);
  Do([&] {
    ASSERT_FALSE(player_->settings()
                     .Set("ui.video.fill.mode", std::string("ambient"))
                     .has_value());
    ASSERT_FALSE(
        player_->settings()
            .Set("ui.video.fill.color", std::string("{color.focus.ring}"))
            .has_value());
    ASSERT_FALSE(player_->settings()
                     .Set("ui.video.fill.filter", std::string("wash"))
                     .has_value());
  });
  theme::Selection selection;
  selection.palette = theme::Palette::kDisplayP3;
  const std::unique_ptr<theme::ThemeFeed> compiled =
      Compiled(selection.palette);
  const std::unique_ptr<theme::ThemeFeed> runtime =
      theme::MakeThemeFeed(Resolver(), selection, diagnostics_);
  ASSERT_NE(compiled, nullptr);
  ASSERT_NE(runtime, nullptr) << Describe(diagnostics_);

  const penumbra::VideoFill expected = Fill(*compiled);
  const penumbra::VideoFill actual = Fill(*runtime);

  EXPECT_NE(expected.colour, penumbra::VideoColour{});
  EXPECT_EQ(actual.colour, expected.colour);
  EXPECT_EQ(actual.filter, expected.filter);
}

}
}
