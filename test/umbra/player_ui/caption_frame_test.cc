#include "umbra/player_ui/caption_frame.h"

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <ios>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/strings/str_cat.h"
#include "gtest/gtest.h"
#include "penumbra/interface/port_types.h"
#include "player_fixture.h"
#include "umbra/player/settings_access.h"
#include "umbra/player/text_track.h"
#include "umbra/player/text_track_routing.h"
#include "umbra/text/caption_style.h"
#include "umbra/text/cea_decoder.h"

namespace umbra::player_ui {
namespace {

using player::TextTrack;
using player::TextTrackKind;
using player::TextTrackMode;

constexpr std::size_t kBudget = 1U << 20U;

bool Contains(const std::string& text, std::string_view part) {
  return text.find(part) != std::string::npos;
}

std::string ReadFile(const std::string& path) {
  const std::ifstream stream(path, std::ios::binary);
  std::ostringstream text;
  text << stream.rdbuf();
  return text.str();
}

class CaptionFrameTest : public player::test::PlayerFixture {
 protected:
  void SetUp() override {
    Create();
    ASSERT_NE(player_, nullptr);
    Do([this] {
      projector_ = std::make_unique<CaptionFrameProjector>(*player_);
    });
  }

  void TearDown() override {
    Do([this] { projector_.reset(); });
    PlayerFixture::TearDown();
  }

  std::shared_ptr<TextTrack> AddTrack(
      TextTrackKind kind = TextTrackKind::kCaptions,
      TextTrackMode mode = TextTrackMode::kShowing) {
    auto track = std::make_shared<TextTrack>(kind, "", "", kBudget);
    track->set_mode(mode);
    Do([&] { player_->text_tracks().Add(track); });
    return track;
  }

  std::shared_ptr<TextTrack> AddVtt(const std::string& body, double at) {
    auto track = AddTrack(TextTrackKind::kSubtitles);
    EXPECT_TRUE(player::internal::LoadTextTrackPayload(
        *track, "WEBVTT\n\n" + body, "utf-8", false));
    track->Update(at);
    return track;
  }

  CaptionFrameInfo Take() {
    CaptionFrameInfo info;
    Do([&] { info = projector_->Take(); });
    return info;
  }

  std::string Json() {
    std::string json;
    Do([&] { json = projector_->Json(); });
    return json;
  }

  void SetUser(std::string_view key, std::string_view value) {
    Do([&] {
      ASSERT_TRUE(player::internal::SettingsAccess::SetUserFromString(
                      player_->settings(), key, value)
                      .ok())
          << key;
    });
  }

  void SuggestStyle(std::string_view id) {
    const std::string theme = absl::StrCat(
        R"({"ui.progress.rest":"line","ui.progress.wake":"hover",)",
        R"("ui.progress.knob":"awake","ui.progress.segments":"none",)",
        R"("ui.progress.preview":"time","ui.time.mode":"elapsed_total",)",
        R"("ui.video.fill.mode":"solid","ui.video.fill.color":"#000000",)",
        R"("text.caption_style.id":")", id, R"("})");
    Do([&] {
      ASSERT_TRUE(player::internal::SettingsAccess::ReplaceTheme(
                      player_->settings(), theme)
                      .ok());
    });
  }

  void SetApp(std::string_view key, std::string_view value) {
    Do([&] {
      ASSERT_TRUE(player::internal::SettingsAccess::SetAppFromString(
                      player_->settings(), key, value)
                      .ok())
          << key;
    });
  }

  void CheckGolden(std::string_view name) {
    const std::string json = Json();
    const std::string path =
        std::string(LUX_CAPTION_GOLDEN_DIR) + "/" + std::string(name) + ".json";
    const std::string expected = ReadFile(path);
    if (expected.empty()) {
      std::ofstream(path, std::ios::binary) << json << '\n';
    }
    ASSERT_FALSE(expected.empty())
        << "recorded the missing golden " << path << "; review and commit it";
    EXPECT_EQ(expected, json + "\n") << path;
  }

  std::unique_ptr<CaptionFrameProjector> projector_;
};

TEST_F(CaptionFrameTest, AnEmptyFrameHasNoCuesAndNoTrackShowing) {
  const CaptionFrameInfo info = Take();
  EXPECT_EQ(info.version, 1U);
  EXPECT_TRUE(info.changed);
  EXPECT_EQ(info.showing, 0U);
  EXPECT_EQ(info.cue_count, 0U);
  const std::string json = Json();
  EXPECT_TRUE(json.starts_with(R"({"version":1,"showing":0,)")) << json;
  EXPECT_TRUE(Contains(json, R"("cues":[])"));
  EXPECT_TRUE(Contains(json, R"("bitmap_cues":[])"));
}

TEST_F(CaptionFrameTest, TurningAssOffHidesAssCuesUntilItIsTurnedOnAgain) {
  auto track = AddTrack(TextTrackKind::kSubtitles);
  ASSERT_TRUE(player::internal::LoadTextTrackPayload(
      *track,
      "[Script Info]\nPlayResX: 640\nPlayResY: 360\n[Events]\n"
      "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, "
      "Effect, Text\n"
      "Dialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,Styled line\n",
      "utf-8", false));
  track->Update(1.5);
  AddVtt("00:00:01.000 --> 00:00:02.000\nPlain line\n", 1.5);
  Take();
  EXPECT_TRUE(Contains(Json(), "Styled line"));

  Do([this] {
    ASSERT_FALSE(player_->settings().Set("text.ass.enabled", false));
  });
  EXPECT_TRUE(Take().changed);
  EXPECT_FALSE(Contains(Json(), "Styled line"));
  EXPECT_TRUE(Contains(Json(), "Plain line"));
  EXPECT_EQ(track->active_cues().size(), 1U);

  Do([this] {
    ASSERT_FALSE(player_->settings().Set("text.ass.enabled", true));
  });
  EXPECT_TRUE(Take().changed);
  EXPECT_TRUE(Contains(Json(), "Styled line"));
}

TEST_F(CaptionFrameTest, AnUnchangedDocumentKeepsItsVersion) {
  AddVtt("00:00.000 --> 00:05.000\nHello", 1.0);
  const CaptionFrameInfo first = Take();
  const CaptionFrameInfo second = Take();
  EXPECT_TRUE(first.changed);
  EXPECT_FALSE(second.changed);
  EXPECT_EQ(first.version, second.version);
  EXPECT_EQ(second.cue_count, 1U);
  EXPECT_EQ(second.showing, 1U);
}

TEST_F(CaptionFrameTest, TheVersionChangesWhenTheShowingCuesChange) {
  const auto track = AddVtt(
      "00:00.000 --> 00:02.000\nOne\n\n00:03.000 --> 00:05.000\nTwo", 1.0);
  const std::uint64_t first = Take().version;
  track->Update(2.5);
  const CaptionFrameInfo gap = Take();
  EXPECT_GT(gap.version, first);
  EXPECT_EQ(gap.cue_count, 0U);
  track->Update(4.0);
  const CaptionFrameInfo second = Take();
  EXPECT_GT(second.version, gap.version);
  EXPECT_TRUE(Contains(Json(), "Two"));
  EXPECT_FALSE(Contains(Json(), "One"));
}

TEST_F(CaptionFrameTest, TheVersionChangesWhenACueChangesContent) {
  const auto track = AddTrack();
  player::TextCue cue;
  cue.start_time = 0;
  cue.end_time = 10;
  player::StyledTextRun run;
  run.text = "before";
  cue.runs.push_back(run);
  ASSERT_TRUE(track->AddCue(cue));
  track->Update(1.0);
  const std::uint64_t first = Take().version;
  const std::vector<player::TextCue> cues = track->cues();
  ASSERT_EQ(cues.size(), 1U);
  track->RemoveCue(cues[0].id);
  cue.runs[0].text = "after";
  ASSERT_TRUE(track->AddCue(cue));
  track->Update(1.0);
  const CaptionFrameInfo second = Take();
  EXPECT_GT(second.version, first);
  EXPECT_TRUE(Contains(Json(), "after"));
}

TEST_F(CaptionFrameTest, OnlyShowingCaptionAndSubtitleTracksContribute) {
  AddVtt("00:00.000 --> 00:05.000\nShown", 1.0);
  const auto hidden =
      AddTrack(TextTrackKind::kCaptions, TextTrackMode::kHidden);
  const auto chapters =
      AddTrack(TextTrackKind::kChapters, TextTrackMode::kShowing);
  const auto disabled =
      AddTrack(TextTrackKind::kSubtitles, TextTrackMode::kDisabled);
  for (const auto& track : {hidden, chapters, disabled}) {
    player::TextCue cue;
    cue.start_time = 0;
    cue.end_time = 10;
    player::StyledTextRun run;
    run.text = "other";
    cue.runs.push_back(run);
    ASSERT_TRUE(track->AddCue(cue));
    track->Update(1.0);
  }
  const CaptionFrameInfo info = Take();
  EXPECT_EQ(info.showing, 1U);
  EXPECT_EQ(info.cue_count, 1U);
  EXPECT_TRUE(Contains(Json(), "Shown"));
  EXPECT_FALSE(Contains(Json(), "other"));
}

TEST_F(CaptionFrameTest, CuesOfTwoShowingTracksCarryTheirTrackPosition) {
  AddVtt("00:00.000 --> 00:05.000\nFirst", 1.0);
  AddVtt("00:00.000 --> 00:05.000\nSecond", 1.0);
  ASSERT_EQ(Take().cue_count, 2U);
  const std::string json = Json();
  EXPECT_TRUE(Contains(json, "\"track\":0,\"id\""));
  EXPECT_TRUE(Contains(json, "\"track\":1,\"id\""));
}

TEST_F(CaptionFrameTest, UserPreferencesOverrideOnlyTheirOwnField) {
  AddVtt("00:00.000 --> 00:05.000\nHello", 1.0);
  Take();
  const std::string before = Json();
  EXPECT_TRUE(Contains(before, R"("font_size_scale":null)"));
  EXPECT_TRUE(Contains(before, R"("background_color":null)"));
  SetUser("text.font_size_percent", "150");
  const CaptionFrameInfo info = Take();
  EXPECT_TRUE(info.changed);
  const std::string after = Json();
  EXPECT_TRUE(Contains(after, R"("font_size_scale":1.5)")) << after;
  EXPECT_TRUE(Contains(after, R"("background_color":null)"));
  EXPECT_TRUE(Contains(after, R"("text_color":null)"));
  SetUser("text.background_colour", "#102030");
  Take();
  EXPECT_TRUE(Contains(Json(), R"("background_color":"#102030")"));
  EXPECT_TRUE(Contains(Json(), R"("font_size_scale":1.5)"));
}

constexpr std::string_view kBundledStyle =
    R"("style":{"id":null,"text":"#f8fafcff","edge_style":null,)"
    R"("outline":null,"shadow":null,"shadows":[],)"
    R"("background":{"colour":"#000000b8","padding":0.667,"radius":0.333},)"
    R"("window":"#00000000","font_family":"default","font_size_scale":1})";

constexpr std::string_view kYellowStyle =
    R"({"format":1,"id":"com.example.captions.yellow","name":"Yellow",)"
    R"("text":{"colour":"#ffff00"},)"
    R"("outline":{"colour":"#000000","width":0.06},)"
    R"("shadow":{"colour":"#00000080","x":0.08,"y":-0.08},)"
    R"("background":{"colour":"#00000000","padding":0.25}})";

TEST_F(CaptionFrameTest, TheDocumentCarriesTheBundledStyleByDefault) {
  Take();
  EXPECT_TRUE(Contains(Json(), kBundledStyle)) << Json();
}

TEST_F(CaptionFrameTest, ARegisteredStyleIsAttachedThroughItsSetting) {
  AddVtt("00:00.000 --> 00:05.000\nHello", 1.0);
  Take();
  Do([this] {
    const text::CaptionStyleReport report =
        projector_->CaptionStyles().Register(kYellowStyle);
    EXPECT_TRUE(report.registered);
    EXPECT_TRUE(report.diagnostics.empty());
  });
  EXPECT_FALSE(Take().changed);
  SetUser("text.caption_style.id", "com.example.captions.yellow");
  EXPECT_TRUE(Take().changed);
  EXPECT_TRUE(Contains(
      Json(),
      R"("style":{"id":"com.example.captions.yellow","text":"#ffff00ff",)"
      R"("edge_style":null,"outline":{"colour":"#000000ff","width":0.06},)"
      R"("shadow":{"colour":"#00000080","x":0.08,"y":-0.08},)"
      R"("shadows":[{"colour":"#00000080","x":0.08,"y":-0.08,"blur":0}],)"
      R"("background":{"colour":"#00000000","padding":0.25,"radius":0.333},)"
      R"("window":"#00000000","font_family":"default","font_size_scale":1})"))
      << Json();
  SetUser("text.caption_style.id", "");
  EXPECT_TRUE(Take().changed);
  EXPECT_TRUE(Contains(Json(), kBundledStyle)) << Json();
}

TEST_F(CaptionFrameTest, AThemeSuggestsAStyleWhenTheAppAndViewerSetNone) {
  AddVtt("00:00.000 --> 00:05.000\nHello", 1.0);
  Do([this] {
    EXPECT_TRUE(projector_->CaptionStyles().Register(kYellowStyle).registered);
  });
  Take();
  SuggestStyle("com.example.captions.yellow");
  EXPECT_TRUE(Take().changed);
  EXPECT_TRUE(Contains(Json(), R"("id":"com.example.captions.yellow")"))
      << Json();
}

TEST_F(CaptionFrameTest, TheAppAndTheViewerReplaceTheThemesSuggestion) {
  AddVtt("00:00.000 --> 00:05.000\nHello", 1.0);
  Do([this] {
    EXPECT_TRUE(projector_->CaptionStyles().Register(kYellowStyle).registered);
  });
  SuggestStyle("com.example.captions.yellow");
  SetApp("text.caption_style.id", "cat.lux.captions.default");
  Take();
  EXPECT_TRUE(Contains(Json(), R"("id":"cat.lux.captions.default")")) << Json();
  SetUser("text.caption_style.id", "com.example.captions.yellow");
  Take();
  EXPECT_TRUE(Contains(Json(), R"("id":"com.example.captions.yellow")"))
      << Json();
  SetUser("text.caption_style.id", "");
  Take();
  EXPECT_TRUE(Contains(Json(), kBundledStyle)) << Json();
}

TEST_F(CaptionFrameTest,
       AThemeSuggestingAStyleThePlayerDoesNotHoldAttachesNone) {
  AddVtt("00:00.000 --> 00:05.000\nHello", 1.0);
  SuggestStyle("com.example.captions.missing");
  Take();
  EXPECT_TRUE(Contains(Json(), kBundledStyle)) << Json();
}

TEST_F(CaptionFrameTest,
       TheSoftStyleOfTheOfficialThemesListsItsBlurredShadows) {
  AddVtt("00:00.000 --> 00:05.000\nHello", 1.0);
  SuggestStyle("cat.lux.captions.soft");
  Take();
  const std::string json = Json();
  EXPECT_TRUE(Contains(
      json,
      R"("style":{"id":"cat.lux.captions.soft","text":"#ffffffff",)"
      R"("edge_style":null,"outline":null,)"
      R"("shadow":null,)"
      R"("shadows":[{"colour":"#000000ff","x":0,"y":0,"blur":2,"unit":"px","opacity":0.85},)"
      R"({"colour":"#000000ff","x":0,"y":1,"blur":4,"unit":"px","opacity":0.75},)"
      R"({"colour":"#000000ff","x":0,"y":2,"blur":12,"unit":"px","opacity":0.5}],)"
      R"("background":{"colour":"#00000000","padding":0,"radius":0},)"))
      << json;
}

TEST_F(CaptionFrameTest, AStyleRegisteredAfterItsSettingIsAttachedAtOnce) {
  SetUser("text.caption_style.id", "com.example.captions.yellow");
  Take();
  EXPECT_TRUE(Contains(Json(), kBundledStyle)) << Json();
  Do([this] {
    EXPECT_TRUE(projector_->CaptionStyles().Register(kYellowStyle).registered);
  });
  EXPECT_TRUE(Take().changed);
  EXPECT_TRUE(Contains(Json(), R"("id":"com.example.captions.yellow")"));
}

TEST_F(CaptionFrameTest,
       AnAttachedStyleLeavesPreferencesAndAuthorStylingAlone) {
  AddVtt("00:00.000 --> 00:05.000\n<c.lime>Hello</c>", 1.0);
  SetUser("text.text_colour", "#102030");
  Take();
  const std::string before = Json();
  Do([this] {
    EXPECT_TRUE(projector_->CaptionStyles().Register(kYellowStyle).registered);
  });
  SetUser("text.caption_style.id", "com.example.captions.yellow");
  EXPECT_TRUE(Take().changed);
  const std::string after = Json();
  const auto section = [](const std::string& json, std::string_view from,
                          std::string_view to) {
    const std::size_t start = json.find(from);
    const std::size_t end = json.find(to);
    return start == std::string::npos || end == std::string::npos
               ? std::string()
               : json.substr(start, end - start);
  };
  EXPECT_FALSE(section(before, R"("preferences")", R"("style")").empty());
  EXPECT_EQ(section(before, R"("preferences")", R"("style")"),
            section(after, R"("preferences")", R"("style")"));
  EXPECT_FALSE(section(before, R"("cues")", R"("region_backgrounds")").empty());
  EXPECT_EQ(section(before, R"("cues")", R"("region_backgrounds")"),
            section(after, R"("cues")", R"("region_backgrounds")"));
  EXPECT_TRUE(Contains(after, R"("text_color":"#102030")"));
}

TEST_F(CaptionFrameTest, DeviceDefaultsFillTheStyleAndRequiredValuesStayApart) {
  penumbra::CaptionPreferences platform;
  platform.background_color =
      penumbra::CaptionColor{.red = 1, .green = 2, .blue = 3};
  platform.defaults.text_color =
      penumbra::CaptionColor{.red = 0xAA, .green = 0xBB, .blue = 0xCC};
  platform.defaults.edge_style = penumbra::CaptionEdgeStyle::kDropShadow;
  platform.defaults.window_color =
      penumbra::CaptionColor{.red = 4, .green = 5, .blue = 6};
  platform.defaults.window_opacity = 0.5;
  platform.defaults.font_family = penumbra::CaptionFontFamily::kCasual;
  platform.defaults.font_size_scale = 1.25;
  const absl::Status signalled = port_.SignalCaptionPreferences(platform);
  ASSERT_TRUE(signalled.ok() || absl::IsFailedPrecondition(signalled))
      << signalled;
  Take();
  const std::string json = Json();
  EXPECT_TRUE(Contains(json, R"("background_color":"#010203")")) << json;
  EXPECT_TRUE(Contains(json, R"("text_color":null)")) << json;
  EXPECT_TRUE(Contains(
      json,
      R"("style":{"id":null,"text":"#aabbccff","edge_style":"drop_shadow",)"
      R"("outline":null,"shadow":null,"shadows":[],)"
      R"("background":{"colour":"#000000b8","padding":0.667,"radius":0.333},)"
      R"("window":"#04050680","font_family":"casual","font_size_scale":1.25})"))
      << json;

  Do([this] {
    EXPECT_TRUE(projector_->CaptionStyles().Register(kYellowStyle).registered);
  });
  SetUser("text.caption_style.id", "com.example.captions.yellow");
  Take();
  const std::string attached = Json();
  EXPECT_TRUE(Contains(attached, R"("text":"#ffff00ff","edge_style":null)"))
      << attached;
  EXPECT_TRUE(Contains(attached, R"("window":"#04050680")")) << attached;
  EXPECT_TRUE(Contains(attached, R"("background_color":"#010203")"));

  SetUser("text.style_source", "settings");
  Take();
  EXPECT_TRUE(Contains(Json(), R"("window":"#00000000")")) << Json();
  EXPECT_TRUE(Contains(Json(), R"("background_color":null)")) << Json();
}

TEST_F(CaptionFrameTest, LayoutSettingsReachTheDocument) {
  Take();
  EXPECT_TRUE(Contains(Json(), R"("safe_area":{"inset_percent":0})"));
  EXPECT_TRUE(Contains(Json(), R"("avoid_controls":true)"));
  SetUser("text.layout.safe_area_percent", "90");
  SetUser("text.layout.avoid_controls", "false");
  EXPECT_TRUE(Take().changed);
  EXPECT_TRUE(Contains(Json(), R"("safe_area":{"inset_percent":5})"));
  EXPECT_TRUE(Contains(Json(), R"("avoid_controls":false)"));
}

TEST_F(CaptionFrameTest, ActiveBitmapCuesAreListedWithGeometryOnly) {
  const auto track = AddTrack();
  player::BitmapCue bitmap;
  bitmap.start_time = 0;
  bitmap.end_time = 4;
  bitmap.width = 3;
  bitmap.height = 2;
  bitmap.rgba.assign(static_cast<std::size_t>(3) * 2 * 4, 0xFF);
  ASSERT_TRUE(track->AddBitmapCue(bitmap));
  const CaptionFrameInfo info = Take();
  EXPECT_EQ(info.cue_count, 0U);
  EXPECT_TRUE(Contains(Json(), R"("width":3,"height":2,"region":null)"));
  EXPECT_TRUE(Contains(Json(), R"("track":0)"));
  EXPECT_FALSE(Contains(Json(), "rgba"));
  EXPECT_FALSE(Contains(Json(), "root_aspect_ratio"));
}

TEST_F(CaptionFrameTest, BitmapRegionsAreProjectedAsPercentages) {
  const auto track = AddTrack();
  player::BitmapCue bitmap;
  bitmap.id = 7;
  bitmap.end_time = 4;
  bitmap.width = 1;
  bitmap.height = 1;
  bitmap.rgba = {1, 2, 3, 4};
  bitmap.has_region = true;
  bitmap.region_x_percent = 25;
  bitmap.region_y_percent = 75;
  bitmap.region_width_percent = 50;
  bitmap.region_height_percent = 20;
  bitmap.root_aspect_ratio = 16.0 / 9.0;
  ASSERT_TRUE(track->AddBitmapCue(bitmap));
  Take();
  EXPECT_TRUE(
      Contains(Json(), R"("region":{"x":25,"y":75,"width":50,"height":20})"))
      << Json();
  EXPECT_TRUE(Contains(Json(), R"("root_aspect_ratio":1.7777777777777777)"))
      << Json();
  const player::SharedBitmapCue held = projector_->Bitmap(0, 7);
  ASSERT_NE(held, nullptr);
  EXPECT_EQ(held->rgba, (std::vector<std::uint8_t>{1, 2, 3, 4}));
  EXPECT_EQ(projector_->Bitmap(1, 7), nullptr);
  EXPECT_EQ(projector_->Bitmap(0, 8), nullptr);
  track->set_mode(player::TextTrackMode::kHidden);
  Take();
  EXPECT_EQ(projector_->Bitmap(0, 7), nullptr);
  EXPECT_EQ(held->width, 1U);
}

TEST_F(CaptionFrameTest, RunBackgroundsAreProjectedAsHexOrNull) {
  const auto track = AddTrack();
  player::TextCue cue;
  cue.start_time = 0;
  cue.end_time = 10;
  player::StyledTextRun plain;
  plain.text = "plain";
  player::StyledTextRun boxed;
  boxed.text = "boxed";
  boxed.has_background_color = true;
  boxed.background_argb = 0x80336699U;
  cue.runs.push_back(plain);
  cue.runs.push_back(boxed);
  ASSERT_TRUE(track->AddCue(cue));
  track->Update(1.0);
  Take();
  const std::string json = Json();
  EXPECT_TRUE(Contains(json, R"("colour":null,"background":null})")) << json;
  EXPECT_TRUE(Contains(json, R"("colour":null,"background":"#33669980"})"))
      << json;
}

TEST_F(CaptionFrameTest, EmphasisAndShearAreProjectedOnlyWhenSet) {
  const auto track = AddTrack();
  player::TextCue cue;
  cue.start_time = 0;
  cue.end_time = 10;
  cue.shear_percent = -16.5;
  player::StyledTextRun plain;
  plain.text = "plain";
  player::StyledTextRun dotted;
  dotted.text = "dotted";
  dotted.emphasis.style = player::TextEmphasisStyle::kOpen;
  dotted.emphasis.symbol = player::TextEmphasisSymbol::kSesame;
  dotted.emphasis.position = player::TextEmphasisPosition::kBefore;
  player::StyledTextRun coloured = dotted;
  coloured.text = "coloured";
  coloured.emphasis.style = player::TextEmphasisStyle::kAuto;
  coloured.emphasis.symbol = player::TextEmphasisSymbol::kCircle;
  coloured.emphasis.position = player::TextEmphasisPosition::kOutside;
  coloured.emphasis.color_argb = 0x80336699U;
  coloured.emphasis.has_color = true;
  cue.runs = {plain, dotted, coloured};
  ASSERT_TRUE(track->AddCue(cue));
  track->Update(1.0);
  Take();
  const std::string json = Json();
  EXPECT_TRUE(Contains(json, R"("background":null},{"text":"dotted")")) << json;
  EXPECT_TRUE(Contains(json, R"("emphasis":{"style":"open","symbol":"sesame",)"
                             R"("position":"before","colour":null}})"))
      << json;
  EXPECT_TRUE(Contains(json, R"("emphasis":{"style":"auto","symbol":"circle",)"
                             R"("position":"outside","colour":"#33669980"}})"))
      << json;
  EXPECT_TRUE(Contains(json, R"("ruby":null,"shear":-16.5})")) << json;
}

TEST_F(CaptionFrameTest, FontSizeBasisHeightIsProjectedPerCue) {
  const auto track = AddTrack();
  player::TextCue sized;
  sized.id = 1;
  sized.start_time = 0;
  sized.end_time = 10;
  sized.font_size_basis_height = 100.0;
  player::StyledTextRun run;
  run.text = "sized";
  run.font_size = 6.5;
  sized.runs.push_back(run);
  player::TextCue pixels;
  pixels.id = 2;
  pixels.start_time = 0;
  pixels.end_time = 10;
  pixels.font_size_basis_height = -3.0;
  run.text = "pixels";
  pixels.runs.push_back(run);
  ASSERT_TRUE(track->AddCue(sized));
  ASSERT_TRUE(track->AddCue(pixels));
  track->Update(1.0);
  Take();
  const std::string json = Json();
  EXPECT_TRUE(Contains(json, R"("font_size_basis_height":100,"runs")")) << json;
  EXPECT_TRUE(Contains(json, R"("font_size_basis_height":0,"runs")")) << json;
  EXPECT_TRUE(Contains(json, R"("font_size":6.5)")) << json;
}

TEST_F(CaptionFrameTest, LineHeightIsProjectedPerCue) {
  const auto track = AddTrack();
  player::TextCue tall;
  tall.id = 1;
  tall.start_time = 0;
  tall.end_time = 10;
  tall.line_height = 7.5;
  tall.font_size_basis_height = 100.0;
  player::TextCue normal;
  normal.id = 2;
  normal.start_time = 0;
  normal.end_time = 10;
  normal.line_height = -2.0;
  ASSERT_TRUE(track->AddCue(tall));
  ASSERT_TRUE(track->AddCue(normal));
  track->Update(1.0);
  Take();
  const std::string json = Json();
  EXPECT_TRUE(
      Contains(json, R"("line_height":7.5,"font_size_basis_height":100)"))
      << json;
  EXPECT_TRUE(Contains(json, R"("line_height":0,"font_size_basis_height":0)"))
      << json;
}

player::TextCue RegionBackgroundCue(uint64_t id, std::string region) {
  player::TextCue cue;
  cue.id = id;
  cue.start_time = 0;
  cue.end_time = 10;
  cue.region = std::move(region);
  cue.has_region_box = true;
  cue.region_x_percent = 10;
  cue.region_y_percent = 20;
  cue.region_width_percent = 95;
  cue.region_height_percent = 25;
  cue.has_region_background = true;
  cue.region_background_argb = 0x80336699U;
  player::StyledTextRun run;
  run.text = "text";
  cue.runs.push_back(run);
  return cue;
}

TEST_F(CaptionFrameTest, RegionBackgroundsAreProjectedOncePerRegion) {
  const auto track = AddTrack();
  ASSERT_TRUE(track->AddCue(RegionBackgroundCue(1, "r")));
  ASSERT_TRUE(track->AddCue(RegionBackgroundCue(2, "r")));
  ASSERT_TRUE(track->AddCue(RegionBackgroundCue(3, "s")));
  track->Update(1.0);
  Take();
  const std::string json = Json();
  EXPECT_TRUE(Contains(
      json, R"("region_backgrounds":[{"track":0,"region":"r","x":10,"y":20,)"
            R"("width":90,"height":25,"colour":"#33669980"},{"track":0,)"
            R"("region":"s","x":10,"y":20,"width":90,"height":25,)"
            R"("colour":"#33669980"}],"region_flows":[],"bitmap_cues")"))
      << json;
}

TEST_F(CaptionFrameTest, SkipsBackgroundsThatPaintNothingOrHaveNoRegion) {
  const auto track = AddTrack();
  auto transparent = RegionBackgroundCue(1, "a");
  transparent.region_background_argb = 0x00336699U;
  auto unboxed = RegionBackgroundCue(2, "b");
  unboxed.has_region_box = false;
  auto unnamed = RegionBackgroundCue(3, "");
  auto infinite = RegionBackgroundCue(4, "d");
  infinite.region_width_percent = std::numeric_limits<double>::infinity();
  for (auto* cue : {&transparent, &unboxed, &unnamed, &infinite}) {
    ASSERT_TRUE(track->AddCue(*cue));
  }
  track->Update(1.0);
  Take();
  EXPECT_TRUE(Contains(
      Json(), R"("region_backgrounds":[],"region_flows":[],"bitmap_cues")"))
      << Json();
}

TEST_F(CaptionFrameTest, TextIsEscaped) {
  const auto track = AddTrack();
  player::TextCue cue;
  cue.start_time = 0;
  cue.end_time = 10;
  player::StyledTextRun run;
  run.text = "say \"hi\"\n\\ ";
  cue.runs.push_back(run);
  ASSERT_TRUE(track->AddCue(cue));
  track->Update(1.0);
  Take();
  const std::string json = Json();
  EXPECT_TRUE(Contains(json, R"(say \"hi\"\u000a\\ )")) << json;
}

TEST_F(CaptionFrameTest, GoldenWebVttDefaultPlacement) {
  AddVtt("00:00.000 --> 00:05.000\nHello", 1.0);
  Take();
  CheckGolden("webvtt_default");
}

TEST_F(CaptionFrameTest, GoldenWebVttLinePositionSizeAndAlignment) {
  AddVtt(
      "00:00.000 --> 00:05.000 line:10% position:20% size:60% align:start\n"
      "Top left",
      1.0);
  Take();
  CheckGolden("webvtt_percent_line");
}

TEST_F(CaptionFrameTest, GoldenWebVttSnappedLines) {
  AddVtt(
      "00:00.000 --> 00:05.000 line:2\nSecond line\n\n"
      "00:00.000 --> 00:05.000 line:-3\nThird from the bottom",
      1.0);
  Take();
  CheckGolden("webvtt_snapped_lines");
}

TEST_F(CaptionFrameTest, GoldenWebVttCentredAndEndAligned) {
  AddVtt(
      "00:00.000 --> 00:05.000 position:75% align:end line:50% size:40%\n"
      "Right\n\n"
      "00:00.000 --> 00:05.000 position:50% align:center line:80%\nMiddle",
      1.0);
  Take();
  CheckGolden("webvtt_alignments");
}

TEST_F(CaptionFrameTest, ExplicitWebVttMidpointKeepsItsInlineOffset) {
  AddVtt(
      "00:00.000 --> 00:05.000 position:50% align:right\n"
      "Midpoint",
      1.0);
  Take();
  const std::string json = Json();
  EXPECT_TRUE(Contains(
      json,
      R"("horizontal":{"from":"start","anchor":"end","unit":"percent","offset":50,"extent":50})"))
      << json;
}

TEST_F(CaptionFrameTest, ResolvesRightToLeftWebVttStartAtTheMidpoint) {
  AddVtt("00:00.000 --> 00:05.000 align:start\n123 <b>שלום</b>", 1.0);
  Take();
  const std::string json = Json();
  EXPECT_TRUE(Contains(json, R"("direction":"rtl","text_align":"right")"))
      << json;
  EXPECT_TRUE(Contains(
      json,
      R"("horizontal":{"from":"start","anchor":"end","unit":"percent","offset":50,"extent":50})"))
      << json;
}

TEST_F(CaptionFrameTest, GoldenWebVttVerticalText) {
  AddVtt("00:00.000 --> 00:05.000 vertical:rl line:1 position:30%\nTall", 1.0);
  Take();
  CheckGolden("webvtt_vertical");
}

TEST_F(CaptionFrameTest, GoldenWebVttVerticalTextGrowingRight) {
  AddVtt("00:00.000 --> 00:05.000 vertical:lr line:1 position:30%\nTall", 1.0);
  Take();
  CheckGolden("webvtt_vertical_growing_right");
}

TEST_F(CaptionFrameTest, GoldenWebVttScrollUpRegion) {
  AddVtt(
      "REGION\nid:roll\nwidth:40%\nlines:2\nregionanchor:0%,100%\n"
      "viewportanchor:10%,90%\nscroll:up\n\n"
      "00:00.000 --> 00:05.000 region:roll\nFirst\n\n"
      "00:00.500 --> 00:05.000 region:roll\nSecond",
      1.0);
  Take();
  CheckGolden("webvtt_scroll_up_region");
}

TEST_F(CaptionFrameTest, RegionFlowsListEachStackedRegionOnce) {
  AddVtt(
      "REGION\nid:fixed\n\n"
      "00:00.000 --> 00:05.000 region:fixed\nOne\n\n"
      "00:00.000 --> 00:05.000 region:fixed\nTwo\n\n"
      "00:00.000 --> 00:05.000 line:1\nPlain",
      1.0);
  Take();
  const std::string json = Json();
  EXPECT_TRUE(Contains(json, R"("region_flows":[{"track":0,"region":"fixed",)"))
      << json;
  EXPECT_TRUE(Contains(json, R"("scroll":false}],"bitmap_cues")")) << json;
}

TEST_F(CaptionFrameTest, VerticalCuesCountSnappedLinesFromTheirStartingEdge) {
  AddVtt("00:00.000 --> 00:05.000 vertical:rl\nLeft", 1.0);
  AddVtt("00:00.000 --> 00:05.000 vertical:lr line:-2\nRight", 1.0);
  AddVtt("00:00.000 --> 00:05.000 vertical:lr line:40%\nPercent", 1.0);
  Take();
  const std::string json = Json();
  EXPECT_TRUE(Contains(
      json,
      R"("writing_mode":"vertical_rl","direction":"ltr","text_align":"centre","placement":"flow","box":{"horizontal":{"from":"end","anchor":"end","unit":"lines","offset":0,"extent":null})"))
      << json;
  EXPECT_TRUE(Contains(
      json,
      R"("writing_mode":"vertical_lr","direction":"ltr","text_align":"centre","placement":"flow","box":{"horizontal":{"from":"start","anchor":"start","unit":"lines","offset":1,"extent":null})"))
      << json;
  EXPECT_TRUE(Contains(
      json,
      R"("writing_mode":"vertical_lr","direction":"ltr","text_align":"centre","placement":"flow","box":{"horizontal":{"from":"start","anchor":"start","unit":"percent","offset":40,"extent":null})"))
      << json;
}

TEST_F(CaptionFrameTest, GoldenWebVttStyledRuns) {
  AddVtt(
      "00:00.000 --> 00:05.000\n<v Bob><b>Bold</b> <i>italic</i> "
      "<u>under</u> <c.yellow>class</c></v>",
      1.0);
  Take();
  CheckGolden("webvtt_styled_runs");
}

TEST_F(CaptionFrameTest, GoldenImscWithAndWithoutAnAttachedStyle) {
  auto track = AddTrack(TextTrackKind::kSubtitles);
  ASSERT_TRUE(player::internal::LoadTextTrackPayload(
      *track,
      R"(<tt xmlns="http://www.w3.org/ns/ttml"
             xmlns:tts="http://www.w3.org/ns/ttml#styling">
           <body><div><p begin="0s" end="5s">Default
             <span tts:color="#336699" tts:backgroundColor="#10203080">styled</span>
           </p></div></body>
         </tt>)",
      "utf-8", false));
  track->Update(1.0);
  ASSERT_EQ(Take().cue_count, 1U);
  CheckGolden("imsc_styled_runs");
  Do([this] {
    EXPECT_TRUE(projector_->CaptionStyles().Register(kYellowStyle).registered);
  });
  SetUser("text.caption_style.id", "com.example.captions.yellow");
  ASSERT_TRUE(Take().changed);
  CheckGolden("imsc_attached_style");
}

struct CeaFeed {
  text::CeaDecoder decoder;
  player::internal::CaptionCueTimeline timeline;

  void Push(TextTrack& track, const std::vector<std::uint8_t>& pairs,
            double time) {
    std::vector<std::uint8_t> data;
    for (std::size_t index = 0; index + 1 < pairs.size(); index += 2) {
      data.insert(data.end(), {0xFC, pairs[index], pairs[index + 1]});
    }
    for (const auto& snapshot : decoder.Push(data, time)) {
      timeline.Apply(track, snapshot);
    }
  }
};

TEST_F(CaptionFrameTest, GoldenCea608PopOnKeepsItsRow) {
  const auto track = AddTrack();
  CeaFeed feed;
  feed.Push(*track,
            {0x14, 0x20, 0x14, 0x20, 0x48, 0x49, 0x14, 0x2F, 0x14, 0x2F}, 1.0);
  track->Update(1.5);
  Take();
  CheckGolden("cea608_pop_on");
}

TEST_F(CaptionFrameTest, GoldenCea608RollUpScrollsRowsWithoutReplacingThem) {
  const auto track = AddTrack();
  CeaFeed feed;
  feed.Push(
      *track,
      {0x14, 0x25, 0x14, 0x25, 0x48, 0x49, 0x14, 0x2D, 0x14, 0x2D, 0x59, 0x4F},
      1.0);
  track->Update(1.5);
  Take();
  const std::string first = Json();
  CheckGolden("cea608_roll_up_two_rows");
  feed.Push(*track, {0x14, 0x2D, 0x14, 0x2D, 0x4F, 0x4B}, 2.0);
  track->Update(2.5);
  const CaptionFrameInfo scrolled = Take();
  EXPECT_TRUE(scrolled.changed);
  EXPECT_NE(Json(), first);
  CheckGolden("cea608_roll_up_scrolled");
}

}
}
