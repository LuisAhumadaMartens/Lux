#include "umbra/ui/view_model_json.h"

#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>

#include "gtest/gtest.h"
#include "harness.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/ui/input.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace umbra::ui {
namespace {

TEST(JsonWriterTest, CompactOutputHasNoWhitespace) {
  JsonWriter out(JsonStyle::kCompact);
  out.Begin('{');
  out.Key("a");
  out.Int(-3);
  out.Key("b");
  out.Begin('[');
  out.Bool(true);
  out.Null();
  out.Double(0.5);
  out.End(']');
  out.Key("c");
  out.Begin('{');
  out.End('}');
  out.End('}');
  EXPECT_EQ(out.Take(), R"({"a":-3,"b":[true,null,0.5],"c":{}})");
}

TEST(JsonWriterTest, IndentedOutputEndsWithANewline) {
  JsonWriter out(JsonStyle::kIndented);
  out.Begin('{');
  out.Key("a");
  out.Begin('[');
  out.Int(1);
  out.Int(2);
  out.End(']');
  out.End('}');
  EXPECT_EQ(out.Take(), "{\n  \"a\": [\n    1,\n    2\n  ]\n}\n");
}

TEST(JsonWriterTest, EscapesQuotesBackslashesAndControlCharacters) {
  JsonWriter out(JsonStyle::kCompact);
  out.String(std::string("a\"b\\c\n\x01", 7));
  EXPECT_EQ(out.Take(), R"("a\"b\\c\u000a\u0001")");
}

TEST(JsonWriterTest, KeepsValidUtf8AndReplacesInvalidBytes) {
  JsonWriter out(JsonStyle::kCompact);
  out.String(
      "Espa\xc3\xb1ol \xe6\x97\xa5 \xf0\x9f\x8e\xac \xff\xc3 \xed\xa0\x80");
  EXPECT_EQ(out.Take(),
            "\"Espa\xc3\xb1ol \xe6\x97\xa5 \xf0\x9f\x8e\xac "
            "\\ufffd\\ufffd \\ufffd\\ufffd\\ufffd\"");
}

TEST(JsonWriterTest, WritesNonFiniteNumbersAsNull) {
  JsonWriter out(JsonStyle::kCompact);
  out.Begin('[');
  out.Double(std::numeric_limits<double>::infinity());
  out.Double(std::numeric_limits<double>::quiet_NaN());
  out.End(']');
  EXPECT_EQ(out.Take(), "[null,null]");
}

TEST(SectionJsonTest, NamesAndVersionsFollowTheSectionOrder) {
  EXPECT_EQ(SectionName(Section::kControls), "controls");
  EXPECT_EQ(SectionName(Section::kMenu), "menu");
  EXPECT_EQ(SectionName(Section::kSeekBar), "seek_bar");
  EXPECT_EQ(SectionName(Section::kFocus), "focus");
  EXPECT_EQ(SectionName(Section::kAnnouncements), "announcements");
  EXPECT_EQ(SectionName(Section::kModes), "modes");
  ViewModel view_model;
  view_model.controls.version = 1;
  view_model.menu.version = 2;
  view_model.seek_bar.version = 3;
  view_model.focus.version = 4;
  view_model.announcements.version = 5;
  view_model.modes.version = 6;
  std::uint64_t expected = 1;
  for (const Section section : kSections) {
    EXPECT_EQ(SectionVersion(view_model, section), expected++);
  }
}

TEST(SectionJsonTest, ControlsCarryTheNumericIdentifierUsedByIntents) {
  Harness harness;
  harness.Prepare(false);
  const std::string json =
      SectionToJson(*harness.Snapshot(), Section::kControls);
  EXPECT_NE(json.find(R"({"control_id":1,"name":"play_pause")"),
            std::string::npos);
  EXPECT_NE(json.find(R"({"control_id":6,"name":"fullscreen")"),
            std::string::npos);
  EXPECT_EQ(json.find('\n'), std::string::npos);
}

TEST(SectionJsonTest, MenuLabelsFromTheStreamAreEscaped) {
  Harness harness;
  MenuNode root;
  root.children.push_back(
      MenuNode{.id = "audio:\"1\"",
               .label_key = "menu.literal",
               .kind = MenuItemKind::kChoice,
               .selected = true,
               .children = {},
               .label_args = {TextArg{.name = "text",
                                      .value = std::string("Caf\xe9 \"A\"")}}});
  harness.Send(SetMenu{.root = std::make_shared<const MenuNode>(root)});
  const std::string json = SectionToJson(*harness.Snapshot(), Section::kMenu);
  EXPECT_NE(json.find(R"("id":"audio:\"1\"")"), std::string::npos);
  EXPECT_NE(json.find("\"text\":\"Caf\\ufffd \\\"A\\\"\""), std::string::npos);
}

TEST(SectionJsonTest, AQualityRowCarriesItsVideoAttributes) {
  Harness harness;
  MenuNode root;
  root.children.push_back(
      MenuNode{.id = "quality:track:v",
               .label_key = "menu.literal",
               .kind = MenuItemKind::kChoice,
               .selected = false,
               .children = {},
               .label_args = {},
               .video = MenuVideo{.width = 3840,
                                  .height = 2160,
                                  .frame_rate = 60,
                                  .codec = QualityCodec::kAv1,
                                  .range = QualityRange::kDolbyVision,
                                  .bitrate_bps = 16'000'000}});
  harness.Send(SetMenu{.root = std::make_shared<const MenuNode>(root)});
  const std::string json = SectionToJson(*harness.Snapshot(), Section::kMenu);
  EXPECT_NE(
      json.find(
          R"("video":{"width":3840,"height":2160,"frame_rate":60,"codec":"av1",)"
          R"("range":"dolby-vision","bitrate_bps":16000000})"),
      std::string::npos)
      << json;
}

TEST(SectionJsonTest, ModesReportThePresentationByName) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(PresentationChanged{.mode = PresentationMode::kFullscreen});
  const std::string json = SectionToJson(*harness.Snapshot(), Section::kModes);
  EXPECT_NE(json.find(R"("presentation":"fullscreen")"), std::string::npos);
  EXPECT_NE(json.find(R"("phase":"playing")"), std::string::npos);
  EXPECT_EQ(PresentationName(PresentationMode::kPictureInPicture),
            "picture_in_picture");
}

TEST(SectionJsonTest, ModesCarryANullPictureRatioUntilAPictureIsKnown) {
  Harness harness;
  harness.Prepare(true);
  EXPECT_TRUE(SectionToJson(*harness.Snapshot(), Section::kModes)
                  .ends_with(R"(,"picture_aspect_ratio":null})"));
  harness.Send(
      PictureChanged{.geometry = PictureGeometry{.display_width = 1080,
                                                 .display_height = 1920,
                                                 .sar_width = 1,
                                                 .sar_height = 1,
                                                 .rotation_degrees = 0,
                                                 .period = 1},
                     .new_period = true});
  EXPECT_TRUE(
      SectionToJson(*harness.Snapshot(), Section::kModes)
          .ends_with(R"(,"picture_aspect_ratio":{"width":9,"height":16}})"));
  harness.Send(SourceCleared{});
  EXPECT_TRUE(SectionToJson(*harness.Snapshot(), Section::kModes)
                  .ends_with(R"(,"picture_aspect_ratio":null})"));
}

TEST(SectionJsonTest, ModesNameTheNoticeToShow) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(PlaybackWarned{.code = base::ErrorCode::kTextInvalid,
                              .severity = base::ErrorSeverity::kDegraded,
                              .retryable = false,
                              .sequence = 3});
  const std::string json = SectionToJson(*harness.Snapshot(), Section::kModes);
  EXPECT_NE(json.find(R"("notice":{"code":6001,"sequence":3},)"),
            std::string::npos)
      << json;
}

TEST(SectionJsonTest, ModesNameALostConnectionAndTheAttemptToRejoin) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(ConnectionChanged{
      .loss = ConnectionLoss{.attempt = 2, .attempt_limit = 3}});
  std::string json = SectionToJson(*harness.Snapshot(), Section::kModes);
  EXPECT_NE(
      json.find(
          R"("notice":{"code":0,"sequence":1,"kind":"connection_lost"},)"),
      std::string::npos)
      << json;
  EXPECT_EQ(json.find("reconnecting"), std::string::npos) << json;
  harness.Send(Waiting{});
  harness.AdvanceMillis(1000);
  json = SectionToJson(*harness.Snapshot(), Section::kModes);
  EXPECT_NE(json.find(R"("reconnecting":{"attempt":2,"attempts":3})"),
            std::string::npos)
      << json;
  harness.Send(ConnectionChanged{.loss = std::nullopt});
  harness.Send(CanPlay{});
  harness.Send(PlaybackStarted{});
  json = SectionToJson(*harness.Snapshot(), Section::kModes);
  EXPECT_NE(json.find(R"("kind":"connection_restored")"), std::string::npos)
      << json;
}

TEST(SectionJsonTest, ModesCarryANullWarningUntilOneStands) {
  Harness harness;
  harness.Prepare(true);
  EXPECT_NE(
      SectionToJson(*harness.Snapshot(), Section::kModes)
          .find(
              R"("error":null,"warning":null,"notice":null,"chrome_visible")"),
      std::string::npos);
  harness.Send(PlaybackWarned{.code = base::ErrorCode::kSourceReadFailed,
                              .severity = base::ErrorSeverity::kDegraded,
                              .retryable = true,
                              .sequence = 1});
  const std::string json = SectionToJson(*harness.Snapshot(), Section::kModes);
  const std::string expected =
      R"("error":null,"warning":{"code":1009,"severity":"degraded",)"
      R"("retryable":true,"sequence":)" +
      std::to_string(harness.Snapshot()->modes.warning->sequence) +
      R"(},"notice":null,"chrome_visible")";
  EXPECT_NE(json.find(expected), std::string::npos) << json;
  harness.Send(LoadStarted{});
  EXPECT_NE(SectionToJson(*harness.Snapshot(), Section::kModes)
                .find(R"("warning":null)"),
            std::string::npos);
}

TEST(SectionJsonTest, SeekBarListsAdMarkersInTimelineOrder) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(AdMarkersChanged{
      .markers = {
          AdTimelineMarker{.start_us = 600'000'000,
                           .duration_us = 30'000'000,
                           .range = true,
                           .style = AdMarkerStyle::kPrimary},
          AdTimelineMarker{
              .start_us = -5, .duration_us = 15'000'000, .played = true}}});
  const auto snapshot = harness.Snapshot();
  ASSERT_EQ(snapshot->seek_bar.ad_markers.size(), 2U);
  EXPECT_EQ(snapshot->seek_bar.ad_markers[0].start_us, 0);
  EXPECT_EQ(snapshot->seek_bar.ad_markers[0].duration_us, 0);
  const std::string json = SectionToJson(*snapshot, Section::kSeekBar);
  EXPECT_NE(
      json.find(
          R"("ad_markers":[{"start_us":0,"duration_us":0,"occupies":"point",)"
          R"("style":"highlight","played":true},{"start_us":600000000,)"
          R"("duration_us":30000000,"occupies":"range","style":"primary",)"
          R"("played":false}])"),
      std::string::npos);
}

TEST(SectionJsonTest, AdMarkersClearWithTheSource) {
  Harness harness;
  harness.Prepare(true);
  const std::uint64_t before = harness.Snapshot()->seek_bar.version;
  harness.Send(
      AdMarkersChanged{.markers = {AdTimelineMarker{.start_us = 10'000'000}}});
  EXPECT_GT(harness.Snapshot()->seek_bar.version, before);
  harness.Send(SourceCleared{});
  EXPECT_TRUE(harness.Snapshot()->seek_bar.ad_markers.empty());
}

}
}
