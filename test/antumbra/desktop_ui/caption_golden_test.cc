#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <memory>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/escaping.h"
#include "caption_conformance_fixture.h"
#include "fake_system_fonts.h"
#include "golden_expect.h"
#include "golden_image.h"
#include "lux/desktop_ui/compose.h"
#include "lux/desktop_ui/desktop_ui.h"
#include "offscreen_presenter.h"
#include "penumbra/desktop/video/presenter.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/system_fonts.h"
#include "scenarios.h"
#include "ui_rig.h"
#include "umbra/player/ass_parser.h"
#include "umbra/player/text_limits.h"
#include "umbra/player/text_track.h"
#include "umbra/player/text_track_routing.h"
#include "umbra/settings/platform.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"
#include "umbra/text/caption_preferences.h"
#include "umbra/text/cea_decoder.h"
#include "umbra/text/ttml_parser.h"

namespace lux::desktop_ui {
namespace {

using testing::Rig;
using testing::UiGpuTest;
using umbra::player::TextCue;
using umbra::player::TextTrack;
using umbra::player::TextTrackKind;
using umbra::player::TextTrackMode;
using umbra::player::internal::test::Container;
using umbra::player::internal::test::VideoCodec;

constexpr std::size_t kTrackBudgetBytes = 1U << 20;
constexpr double kPresentationOffsetSeconds = 0.5;

std::string Fixture(const std::string& name,
                    const char* directory = LUX_UI_CAPTION_FIXTURE_DIR) {
  const std::optional<std::string> bytes =
      testing::ReadFile(std::string(directory) + "/" + name);
  EXPECT_TRUE(bytes.has_value()) << name;
  return bytes.value_or(std::string());
}

std::unique_ptr<TextTrack> NewTrack(TextTrackKind kind) {
  auto track = std::make_unique<TextTrack>(kind, "", "en", kTrackBudgetBytes);
  track->set_mode(TextTrackMode::kShowing);
  return track;
}

std::vector<TextCue> ActiveAt(TextTrack& track, double seconds) {
  track.Update(seconds);
  return track.active_cues();
}

std::vector<std::uint8_t> Cc608(const std::vector<std::uint8_t>& bytes) {
  constexpr std::uint8_t kField1Valid = 0xFC;
  std::vector<std::uint8_t> padded = bytes;
  if (padded.size() % 2 != 0) {
    padded.push_back(0);
  }
  std::vector<std::uint8_t> data;
  for (std::size_t index = 0; index < padded.size(); index += 2) {
    data.insert(data.end(), {kField1Valid, padded[index], padded[index + 1]});
  }
  return data;
}

std::vector<std::uint8_t> Cc708(
    std::uint8_t sequence,
    std::initializer_list<std::vector<std::uint8_t>> parts) {
  constexpr std::uint8_t kPacketStart = 0xFF;
  constexpr std::uint8_t kPacketData = 0xFE;
  constexpr std::uint8_t kServiceOne = 0x20;
  std::vector<std::uint8_t> packet = {kServiceOne};
  for (const auto& part : parts) {
    packet.insert(packet.end(), part.begin(), part.end());
  }
  packet.front() |= static_cast<std::uint8_t>(packet.size() - 1);
  if (packet.size() % 2 == 0) {
    packet.push_back(0);
  }
  std::vector<std::uint8_t> data = {
      kPacketStart,
      static_cast<std::uint8_t>((sequence << 6) | ((packet.size() + 1) / 2)),
      packet.front()};
  for (std::size_t index = 1; index < packet.size(); index += 2) {
    data.insert(data.end(), {kPacketData, packet[index], packet[index + 1]});
  }
  return data;
}

std::vector<std::uint8_t> Ascii(std::string_view text) {
  return {text.begin(), text.end()};
}

std::vector<std::uint8_t> Join(
    std::initializer_list<std::vector<std::uint8_t>> parts) {
  std::vector<std::uint8_t> joined;
  for (const auto& part : parts) {
    joined.insert(joined.end(), part.begin(), part.end());
  }
  return joined;
}

struct CeaStep {
  std::string golden;
  std::string_view visible_text;
  std::vector<std::uint8_t> data;
};

TextCue PlainCue(std::string text) {
  TextCue cue;
  cue.start_time = 0;
  cue.end_time = 1;
  umbra::player::StyledTextRun run;
  run.text = std::move(text);
  cue.runs.push_back(std::move(run));
  return cue;
}

struct RegionLabel {
  std::string_view text;
  double position;
  double line;
  std::string_view inline_align;
  std::string_view inline_anchor;
  std::string_view block_anchor;
};

constexpr std::array<RegionLabel, 4> kFourRegionLabels = {{
    {.text = "start/before",
     .position = 0,
     .line = 0,
     .inline_align = "start",
     .inline_anchor = "line-left",
     .block_anchor = "start"},
    {.text = "end/before",
     .position = 100,
     .line = 0,
     .inline_align = "end",
     .inline_anchor = "line-right",
     .block_anchor = "start"},
    {.text = "start/after",
     .position = 0,
     .line = 100,
     .inline_align = "start",
     .inline_anchor = "line-left",
     .block_anchor = "end"},
    {.text = "end/after",
     .position = 100,
     .line = 100,
     .inline_align = "end",
     .inline_anchor = "line-right",
     .block_anchor = "end"},
}};

class CaptionGoldenTest : public UiGpuTest {
 protected:
  static std::unique_ptr<Rig> CaptionRig(
      std::vector<TextCue> cues, double seconds,
      const penumbra::CaptionPreferences& preferences = {}) {
    std::unique_ptr<Rig> rig = MakeRig(testing::RigOptions{});
    if (rig == nullptr) {
      return nullptr;
    }
    testing::Playing(rig->harness);
    rig->ui->SetCaptionPreferences(preferences);
    rig->ui->SetCaptionCues(std::move(cues),
                            static_cast<std::int64_t>(seconds * 1.0e6));
    return rig;
  }

  static void Golden(const std::string& name, std::vector<TextCue> cues,
                     double seconds,
                     const penumbra::CaptionPreferences& preferences = {},
                     const std::string& artefact_suffix = {}) {
    ASSERT_FALSE(cues.empty()) << name;
    std::unique_ptr<Rig> rig =
        CaptionRig(std::move(cues), seconds, preferences);
    if (rig == nullptr) {
      return;
    }
    testing::ExpectGolden(name, rig->Render(), artefact_suffix);
  }

  static std::optional<penumbra::desktop::RgbaImage> RenderWithoutControls(
      std::vector<TextCue> cues, double seconds) {
    std::unique_ptr<Rig> rig = CaptionRig(std::move(cues), seconds);
    if (rig == nullptr) {
      return std::nullopt;
    }
    constexpr std::int64_t kControlsHideMillis = 3500;
    rig->harness.AdvanceMillis(kControlsHideMillis);
    return rig->Render();
  }

  struct W3cCheckpoint {
    const char* golden;
    double seconds;
  };

  static void W3cTextGolden(const char* vector,
                            std::initializer_list<W3cCheckpoint> checkpoints) {
    auto track = NewTrack(TextTrackKind::kSubtitles);
    ASSERT_TRUE(umbra::player::internal::LoadTextTrackPayload(
        *track, Fixture(std::string(vector) + ".ttml", LUX_W3C_IMSC_DIR), "",
        false));
    for (const W3cCheckpoint& checkpoint : checkpoints) {
      SCOPED_TRACE(checkpoint.golden);
      auto cues = ActiveAt(*track, checkpoint.seconds);
      ASSERT_FALSE(cues.empty());
      const auto frame =
          RenderWithoutControls(std::move(cues), checkpoint.seconds);
      if (!frame.has_value()) {
        return;
      }
      testing::ExpectGolden(checkpoint.golden, *frame);
    }
  }

  static void ExpectW3cTextFrame(const std::string& name,
                                 const std::vector<TextCue>& reference,
                                 const std::vector<TextCue>& player,
                                 double seconds) {
    ASSERT_FALSE(reference.empty()) << name;
    ASSERT_FALSE(player.empty()) << name;
    const auto expected = RenderWithoutControls(reference, seconds);
    if (!expected.has_value()) {
      return;
    }
    const auto actual = RenderWithoutControls(player, seconds);
    ASSERT_TRUE(actual.has_value());
    testing::ExpectGolden(name, *expected);
    testing::ExpectGolden(name, *actual, "-player");
  }

  static void StyleGolden(const std::string& name,
                          const penumbra::CaptionPreferences& preferences) {
    Golden(name, {PlainCue("Style preference caption")},
           kPresentationOffsetSeconds, preferences);
  }

  static void LayoutGolden(const std::string& name,
                           const CaptionLayoutOptions& layout,
                           bool hide_controls = false) {
    std::unique_ptr<Rig> rig = CaptionRig({PlainCue("Layout setting caption")},
                                          kPresentationOffsetSeconds);
    if (rig == nullptr) {
      return;
    }
    rig->ui->SetCaptionLayout(layout);
    if (hide_controls) {
      constexpr std::int64_t kControlsHideMillis = 3500;
      rig->harness.AdvanceMillis(kControlsHideMillis);
    }
    testing::ExpectGolden(name, rig->Render());
  }

  static void PayloadGolden(const std::string& name,
                            const std::string& fixture) {
    auto track = NewTrack(TextTrackKind::kSubtitles);
    ASSERT_TRUE(umbra::player::internal::LoadTextTrackPayload(
        *track, Fixture(fixture), "", false))
        << fixture;
    const std::vector<TextCue> all = track->cues();
    ASSERT_FALSE(all.empty());
    const double seconds = all.front().start_time + kPresentationOffsetSeconds;
    Golden(name, ActiveAt(*track, seconds), seconds);
  }

  static void ImscImageGolden(TextTrack& track,
                              const std::string& artefact_suffix = {}) {
    ASSERT_TRUE(track.cues().empty());
    ASSERT_EQ(track.bitmap_cues().size(), 1U);
    constexpr double kBeginSeconds = 1.0;
    constexpr double kShownSeconds = 2.0;
    constexpr double kEndSeconds = 3.0;
    EXPECT_TRUE(track.ActiveBitmapCues(0.999).empty());
    EXPECT_EQ(track.ActiveBitmapCues(kBeginSeconds).size(), 1U);
    auto bitmaps = track.ActiveBitmapCues(kShownSeconds);
    ASSERT_EQ(bitmaps.size(), 1U);
    EXPECT_EQ(track.ActiveBitmapCues(2.999).size(), 1U);
    EXPECT_TRUE(track.ActiveBitmapCues(kEndSeconds).empty());
    auto rig = CaptionRig({}, kShownSeconds);
    if (rig == nullptr) {
      return;
    }
    const auto blank = rig->Render();
    rig->ui->SetCaptionBitmaps(std::move(bitmaps));
    testing::ExpectGolden("caption_imsc_image", rig->Render(), artefact_suffix);
    rig->ui->SetCaptionBitmaps(track.ActiveBitmapCues(kEndSeconds));
    rig->ui->SetCaptionCues({}, static_cast<std::int64_t>(kEndSeconds * 1.0e6));
    EXPECT_EQ(rig->Render().pixels, blank.pixels);
  }

  static void CeaGoldenSequence(std::initializer_list<CeaStep> steps) {
    auto track = NewTrack(TextTrackKind::kCaptions);
    umbra::player::internal::CaptionCueTimeline timeline;
    umbra::text::CeaDecoder decoder;
    constexpr double kStartSeconds = 1.0;
    constexpr double kStepSeconds = 1.0;
    double time = kStartSeconds;
    for (const auto& step : steps) {
      for (const auto& snapshot : decoder.Push(step.data, time)) {
        timeline.Apply(*track, snapshot);
      }
      time += kStepSeconds;
    }

    std::unique_ptr<Rig> rig = CaptionRig({}, kStartSeconds);
    if (rig == nullptr) {
      return;
    }
    time = kStartSeconds + kPresentationOffsetSeconds;
    for (const auto& step : steps) {
      SCOPED_TRACE(::testing::Message() << "Media time " << time << " s");
      std::vector<TextCue> cues = ActiveAt(*track, time);
      std::string visible_text;
      for (const auto& cue : cues) {
        for (const auto& run : cue.runs) {
          visible_text += run.text;
        }
      }
      EXPECT_EQ(visible_text, step.visible_text);
      rig->ui->SetCaptionCues(std::move(cues),
                              static_cast<std::int64_t>(time * 1.0e6));
      testing::ExpectGolden(step.golden, rig->Render());
      time += kStepSeconds;
    }
  }

  static void CeaContainerGoldens(Container container,
                                  const std::string& cea608_golden,
                                  const std::string& cea708_golden) {
    using umbra::player::internal::test::CaptionFrameSeconds;
    using umbra::player::internal::test::DecodeScriptedCaptions;
    const double seconds = std::midpoint(CaptionFrameSeconds(container, 4),
                                         CaptionFrameSeconds(container, 5));
    for (const VideoCodec codec : {VideoCodec::kH264, VideoCodec::kHevc}) {
      SCOPED_TRACE(codec == VideoCodec::kH264 ? "H.264" : "HEVC");
      const std::string artefact_suffix =
          codec == VideoCodec::kHevc ? "-hevc" : "";
      auto tracks = DecodeScriptedCaptions(container, codec);
      ASSERT_TRUE(tracks.contains("CC1"));
      ASSERT_TRUE(tracks.contains("SERVICE1"));
      CeaTrackGolden(cea608_golden, std::move(tracks.at("CC1")), seconds, "HI",
                     artefact_suffix);
      CeaTrackGolden(cea708_golden, std::move(tracks.at("SERVICE1")), seconds,
                     "OK", artefact_suffix);
    }
  }

 private:
  static void CeaTrackGolden(const std::string& name, std::vector<TextCue> cues,
                             double seconds, std::string_view expected_text,
                             const std::string& artefact_suffix) {
    SCOPED_TRACE(name);
    auto track = NewTrack(TextTrackKind::kCaptions);
    for (auto& cue : cues) {
      ASSERT_TRUE(track->AddCue(std::move(cue)));
    }
    auto active = ActiveAt(*track, seconds);
    ASSERT_EQ(active.size(), 1U);
    ASSERT_EQ(active.front().runs.size(), 1U);
    EXPECT_EQ(active.front().runs.front().text, expected_text);
    penumbra::CaptionPreferences preferences;
    preferences.font_size_scale = 2.5;
    Golden(name, std::move(active), seconds, preferences, artefact_suffix);
  }
};

TEST_P(CaptionGoldenTest, WebVttSidecar) {
  PayloadGolden("caption_webvtt_sidecar", "sidecar.vtt");
}

TEST_P(CaptionGoldenTest, WebVttHlsSegmentWithTimestampMap) {
  auto track = NewTrack(TextTrackKind::kSubtitles);
  constexpr double kPtsRolloverSeconds = (std::uint64_t{1} << 33) / 90000.0;
  ASSERT_TRUE(umbra::player::internal::LoadTextTrackPayload(
      *track, Fixture("hls.vtt"), "", false, kPtsRolloverSeconds));
  EXPECT_TRUE(ActiveAt(*track, kPtsRolloverSeconds + 1.5).empty());
  const double seconds = kPtsRolloverSeconds + 2.5;
  Golden("caption_hls_webvtt", ActiveAt(*track, seconds), seconds);
  EXPECT_TRUE(ActiveAt(*track, kPtsRolloverSeconds + 4.5).empty());
}

TEST_P(CaptionGoldenTest, WebVttFromHlsRendition) {
  auto cues =
      umbra::player::internal::test::DecodeHlsWebVtt(Fixture("hls.vtt"));
  ASSERT_EQ(cues.size(), 1U);
  EXPECT_EQ(cues.front().start_time, 2.0);
  EXPECT_EQ(cues.front().end_time, 4.0);
  auto track = NewTrack(TextTrackKind::kSubtitles);
  ASSERT_TRUE(track->AddCue(std::move(cues.front())));
  EXPECT_TRUE(ActiveAt(*track, 1.999).empty());
  Golden("caption_hls_webvtt", ActiveAt(*track, 2.0), 2.0, {}, "-rendition");
  EXPECT_TRUE(ActiveAt(*track, 4.0).empty());
}

TEST_P(CaptionGoldenTest, WebVttFromDashAdaptationSet) {
  auto cues =
      umbra::player::internal::test::DecodeDashWebVtt(Fixture("sidecar.vtt"));
  ASSERT_EQ(cues.size(), 2U);
  EXPECT_EQ(cues.front().start_time, 4.0);
  EXPECT_EQ(cues.front().end_time, 6.0);
  EXPECT_EQ(cues.back().start_time, 7.0);
  EXPECT_EQ(cues.back().end_time, 8.0);
  auto track = NewTrack(TextTrackKind::kSubtitles);
  for (auto& cue : cues) {
    ASSERT_TRUE(track->AddCue(std::move(cue)));
  }
  EXPECT_TRUE(ActiveAt(*track, 3.999).empty());
  Golden("caption_webvtt_sidecar", ActiveAt(*track, 4.0), 4.0, {}, "-dash");
  EXPECT_TRUE(ActiveAt(*track, 6.0).empty());
  EXPECT_EQ(ActiveAt(*track, 7.0).size(), 1U);
  EXPECT_TRUE(ActiveAt(*track, 8.0).empty());
}

TEST_P(CaptionGoldenTest, WebVttPlacement) {
  PayloadGolden("caption_webvtt_placement", "placement.vtt");
}

TEST_P(CaptionGoldenTest, WebVttStyleBlock) {
  PayloadGolden("caption_webvtt_style_block", "style_block.vtt");
}

TEST_P(CaptionGoldenTest, WebVttStyleBlockDisabled) {
  auto track = NewTrack(TextTrackKind::kSubtitles);
  ASSERT_TRUE(umbra::player::internal::LoadTextTrackPayload(
      *track, Fixture("style_block.vtt"), "", false, 0.0, nullptr,
      {.webvtt_style_blocks = false,
       .ttml_max_document_bytes =
           umbra::player::internal::kDefaultTtmlDocumentBytes,
       .live_limits = nullptr}));
  Golden("caption_webvtt_style_block_disabled",
         ActiveAt(*track, kPresentationOffsetSeconds),
         kPresentationOffsetSeconds);
}

TEST_P(CaptionGoldenTest, WebVttFromMp4) {
  for (const auto& [container, name] :
       {std::pair{Container::kProgressiveMp4, "progressive MP4"},
        std::pair{Container::kFragmentedMp4, "fragmented MP4"}}) {
    SCOPED_TRACE(name);
    auto tracks = umbra::player::internal::test::DecodeMp4WebVtt(container);
    ASSERT_EQ(tracks.size(), 1U);
    ASSERT_TRUE(tracks.contains("wvtt"));
    auto& cues = tracks.at("wvtt");
    ASSERT_EQ(cues.size(), 1U);
    ASSERT_EQ(cues.front().runs.size(), 1U);
    EXPECT_EQ(cues.front().runs.front().text, "WebVTT from MP4");
    auto track = NewTrack(TextTrackKind::kSubtitles);
    ASSERT_TRUE(track->AddCue(std::move(cues.front())));
    EXPECT_TRUE(ActiveAt(*track, 0.999).empty());
    constexpr double kStartSeconds = 1.0;
    Golden("caption_mp4_webvtt", ActiveAt(*track, kStartSeconds),
           kStartSeconds);
    EXPECT_EQ(ActiveAt(*track, 1.999).size(), 1U);
    EXPECT_TRUE(ActiveAt(*track, 2.0).empty());
  }
}

TEST_P(CaptionGoldenTest, SubRipSidecar) {
  PayloadGolden("caption_subrip", "sidecar.srt");
}

TEST_P(CaptionGoldenTest, SubRipFromMatroska) {
  auto tracks = umbra::player::internal::test::DecodeMatroskaSubRip();
  ASSERT_EQ(tracks.size(), 1U);
  ASSERT_TRUE(tracks.contains("srt"));
  auto& cues = tracks.at("srt");
  ASSERT_EQ(cues.size(), 2U);
  EXPECT_NE(cues.front().id, cues.back().id);
  auto track = NewTrack(TextTrackKind::kSubtitles);
  for (auto& cue : cues) {
    ASSERT_TRUE(track->AddCue(std::move(cue)));
  }

  constexpr double kStartSeconds = 1.25;
  constexpr double kOverlapSeconds = 1.75;
  constexpr double kFirstEndSeconds = 2.0;
  constexpr double kSecondEndSeconds = 2.5;
  EXPECT_TRUE(ActiveAt(*track, 1.249).empty());
  auto active = ActiveAt(*track, kStartSeconds);
  ASSERT_EQ(active.size(), 1U);
  ASSERT_EQ(active.front().runs.size(), 1U);
  EXPECT_EQ(active.front().runs.front().text,
            "SubRip from Matroska\nCaf\xC3\xA9");
  Golden("caption_matroska_subrip", std::move(active), kStartSeconds);
  EXPECT_EQ(ActiveAt(*track, 1.749).size(), 1U);
  auto overlapping = ActiveAt(*track, kOverlapSeconds);
  ASSERT_EQ(overlapping.size(), 2U);
  ASSERT_EQ(overlapping.back().runs.size(), 1U);
  EXPECT_EQ(overlapping.back().runs.front().text, "Second Matroska cue");
  Golden("caption_matroska_subrip_overlap", std::move(overlapping),
         kOverlapSeconds);
  EXPECT_EQ(ActiveAt(*track, 1.999).size(), 2U);
  const auto remaining = ActiveAt(*track, kFirstEndSeconds);
  ASSERT_EQ(remaining.size(), 1U);
  ASSERT_EQ(remaining.front().runs.size(), 1U);
  EXPECT_EQ(remaining.front().runs.front().text, "Second Matroska cue");
  EXPECT_EQ(ActiveAt(*track, 2.499).size(), 1U);
  EXPECT_TRUE(ActiveAt(*track, kSecondEndSeconds).empty());
}

TEST_P(CaptionGoldenTest, ImscTextSidecar) {
  PayloadGolden("caption_imsc_text", "imsc_text.ttml");
}

TEST_P(CaptionGoldenTest, ImscImageSidecar) {
  auto track = NewTrack(TextTrackKind::kSubtitles);
  ASSERT_TRUE(umbra::player::internal::LoadTextTrackPayload(
      *track, Fixture("imsc_image.ttml"), "", false));
  ImscImageGolden(*track);
}

TEST_P(CaptionGoldenTest, W3cImscTextOrigin) {
  auto track = NewTrack(TextTrackKind::kSubtitles);
  ASSERT_TRUE(umbra::player::internal::LoadTextTrackPayload(
      *track, Fixture("Origin002.ttml", LUX_W3C_IMSC_DIR), "", false));
  constexpr double kFrameSeconds = 0.5;
  auto cues = ActiveAt(*track, kFrameSeconds);
  ASSERT_EQ(cues.size(), 1U);
  auto rig = CaptionRig(std::move(cues), kFrameSeconds);
  if (rig == nullptr) {
    return;
  }
  constexpr std::int64_t kControlsHideMillis = 3500;
  rig->harness.AdvanceMillis(kControlsHideMillis);
  testing::ExpectGolden("caption_w3c_imsc_text_origin", rig->Render());
}

TEST_P(CaptionGoldenTest, W3cImscTextFourRegions) {
  auto track = NewTrack(TextTrackKind::kSubtitles);
  ASSERT_TRUE(umbra::player::internal::LoadTextTrackPayload(
      *track, Fixture("four-active-regions-001.ttml", LUX_W3C_IMSC_DIR), "",
      false));
  constexpr double kFrameSeconds = 0.5;
  constexpr double kRegionPercent = 50;
  const std::vector<TextCue> cues = ActiveAt(*track, kFrameSeconds);
  ASSERT_EQ(cues.size(), kFourRegionLabels.size());
  std::vector<TextCue> anchored;
  for (const RegionLabel& label : kFourRegionLabels) {
    const auto cue = std::ranges::find_if(cues, [&](const TextCue& candidate) {
      return !candidate.runs.empty() &&
             candidate.runs.front().text == label.text;
    });
    ASSERT_NE(cue, cues.end()) << label.text;
    TextCue expected;
    expected.start_time = cue->start_time;
    expected.end_time = cue->end_time;
    expected.runs = cue->runs;
    expected.font_size_basis_height = cue->font_size_basis_height;
    expected.size = kRegionPercent;
    expected.position = label.position;
    expected.position_alignment = label.inline_anchor;
    expected.alignment = label.inline_align;
    expected.line = label.line;
    expected.line_alignment = label.block_anchor;
    expected.line_auto = false;
    expected.snap_to_lines = false;
    anchored.push_back(std::move(expected));
  }
  const auto reference = RenderWithoutControls(anchored, kFrameSeconds);
  if (!reference.has_value()) {
    return;
  }
  const auto actual = RenderWithoutControls(cues, kFrameSeconds);
  ASSERT_TRUE(actual.has_value());
  testing::ExpectGolden("caption_w3c_imsc_text_four_regions", *reference);
  testing::ExpectGolden("caption_w3c_imsc_text_four_regions", *actual,
                        "-player");
}

TEST_P(CaptionGoldenTest, W3cImscTextEmphasis) {
  W3cTextGolden(
      "textEmphasis001",
      {{.golden = "caption_w3c_imsc_text_emphasis_001", .seconds = 0.5}});
  W3cTextGolden(
      "textEmphasis002",
      {{.golden = "caption_w3c_imsc_text_emphasis_002", .seconds = 0.5}});
  W3cTextGolden(
      "textEmphasis003",
      {{.golden = "caption_w3c_imsc_text_emphasis_003", .seconds = 0.5}});
  W3cTextGolden(
      "textEmphasis004",
      {{.golden = "caption_w3c_imsc_text_emphasis_004_at_0s", .seconds = 0.5},
       {.golden = "caption_w3c_imsc_text_emphasis_004_at_1s", .seconds = 1.5},
       {.golden = "caption_w3c_imsc_text_emphasis_004_at_2s", .seconds = 2.5},
       {.golden = "caption_w3c_imsc_text_emphasis_004_at_3s", .seconds = 3.5},
       {.golden = "caption_w3c_imsc_text_emphasis_004_at_4s", .seconds = 4.5},
       {.golden = "caption_w3c_imsc_text_emphasis_004_at_5s", .seconds = 5.5},
       {.golden = "caption_w3c_imsc_text_emphasis_004_at_6s", .seconds = 6.5},
       {.golden = "caption_w3c_imsc_text_emphasis_004_at_7s", .seconds = 7.5}});
}

TEST_P(CaptionGoldenTest, W3cImscTextShear) {
  W3cTextGolden(
      "shear001",
      {{.golden = "caption_w3c_imsc_text_shear_001_at_0s", .seconds = 0.5},
       {.golden = "caption_w3c_imsc_text_shear_001_at_1s", .seconds = 1.5},
       {.golden = "caption_w3c_imsc_text_shear_001_at_2s", .seconds = 2.5},
       {.golden = "caption_w3c_imsc_text_shear_001_at_3s", .seconds = 3.5},
       {.golden = "caption_w3c_imsc_text_shear_001_at_4s", .seconds = 4.5},
       {.golden = "caption_w3c_imsc_text_shear_001_at_5s", .seconds = 5.5}});
  W3cTextGolden("shear002", {{.golden = "caption_w3c_imsc_text_shear_002",
                              .seconds = 0.5}});
  W3cTextGolden("shear003", {{.golden = "caption_w3c_imsc_text_shear_003",
                              .seconds = 0.5}});
}

constexpr std::string_view kTtmlOpen =
    R"(<tt xmlns="http://www.w3.org/ns/ttml" )"
    R"(xmlns:tts="http://www.w3.org/ns/ttml#styling" xml:lang="en">)";
constexpr std::string_view kTtmlClose = "</tt>";

std::vector<TextCue> W3cCuesAt(const std::string& document, double seconds) {
  auto track = NewTrack(TextTrackKind::kSubtitles);
  EXPECT_TRUE(umbra::player::internal::LoadTextTrackPayload(*track, document,
                                                            "", false));
  return ActiveAt(*track, seconds);
}

std::vector<TextCue> W3cVectorAt(const std::string& vector, double seconds) {
  return W3cCuesAt(Fixture(vector + ".ttml", LUX_W3C_IMSC_DIR), seconds);
}

std::string W3cBody(std::string_view body) {
  return std::string(kTtmlOpen) + "<body><div>" + std::string(body) +
         "</div></body>" + std::string(kTtmlClose);
}

umbra::player::StyledTextRun W3cRun(std::string text) {
  umbra::player::StyledTextRun run;
  run.text = std::move(text);
  return run;
}

TextCue W3cRegionCue(std::vector<std::string> lines, double start, double end) {
  TextCue cue;
  cue.start_time = start;
  cue.end_time = end;
  for (std::string& line : lines) {
    if (!cue.runs.empty()) {
      cue.runs.push_back(W3cRun("\n"));
    }
    cue.runs.push_back(W3cRun(std::move(line)));
  }
  cue.region = "r1";
  cue.alignment = "start";
  cue.position = 0;
  cue.position_alignment = "line-left";
  cue.size = 100;
  cue.line = 0;
  cue.line_alignment = "start";
  cue.line_auto = false;
  cue.snap_to_lines = false;
  cue.size_is_region_extent = true;
  cue.has_region_box = true;
  return cue;
}

TEST_P(CaptionGoldenTest, W3cImscTextTimeContainment) {
  constexpr std::string_view kFirst =
      "This first sentence persists for 5 seconds.";
  constexpr std::string_view kSecond =
      "This second sentence persists for 10 seconds";
  constexpr double kBothSeconds = 4.5;
  constexpr double kSecondSeconds = 5.5;
  const std::string reference =
      W3cBody(R"(<p begin="0s" end="5s">)" + std::string(kFirst) + " " +
              std::string(kSecond) + R"(</p><p begin="5s" end="10s">)" +
              std::string(kSecond) + "</p>");
  ExpectW3cTextFrame("caption_w3c_imsc_text_time_containment_at_4_5s",
                     W3cCuesAt(reference, kBothSeconds),
                     W3cVectorAt("BasicTimeContainment001", kBothSeconds),
                     kBothSeconds);
  ExpectW3cTextFrame("caption_w3c_imsc_text_time_containment_at_5_5s",
                     W3cCuesAt(reference, kSecondSeconds),
                     W3cVectorAt("BasicTimeContainment001", kSecondSeconds),
                     kSecondSeconds);
}

TEST_P(CaptionGoldenTest, W3cImscTextLineHeightNormal) {
  constexpr double kFrameSeconds = 0.5;
  const std::string reference =
      W3cBody(R"(<p begin="0s" end="10s">The line height of this <br/>)"
              "two-row caption is normal.</p>");
  ExpectW3cTextFrame("caption_w3c_imsc_text_line_height_normal",
                     W3cCuesAt(reference, kFrameSeconds),
                     W3cVectorAt("LineHeight001", kFrameSeconds),
                     kFrameSeconds);
}

TEST_P(CaptionGoldenTest, W3cImscTextDecorationNone) {
  constexpr double kFrameSeconds = 0.5;
  const std::string reference =
      W3cBody(R"(<p begin="0s" end="10s">This text has no decoration.</p>)");
  ExpectW3cTextFrame("caption_w3c_imsc_text_decoration_none",
                     W3cCuesAt(reference, kFrameSeconds),
                     W3cVectorAt("TextDecoration001", kFrameSeconds),
                     kFrameSeconds);
}

TEST_P(CaptionGoldenTest, W3cImscTextDisplayAlignBefore) {
  constexpr double kFrameSeconds = 0.5;
  constexpr std::uint32_t kBlack = 0xFF000000;
  TextCue expected = W3cRegionCue(
      {"This text is aligned with", "the before edge of the region."}, 0, 10);
  expected.has_region_background = true;
  expected.region_background_argb = kBlack;
  ExpectW3cTextFrame("caption_w3c_imsc_text_display_align_before", {expected},
                     W3cVectorAt("DisplayAlign001", kFrameSeconds),
                     kFrameSeconds);
}

TEST_P(CaptionGoldenTest, W3cImscTextWritingModeRightToLeft) {
  constexpr double kFrameSeconds = 0.5;
  constexpr std::uint32_t kBlack = 0xFF000000;
  constexpr std::uint32_t kWhite = 0xFFFFFFFF;
  TextCue expected = W3cRegionCue(
      {"This text is displayed right to left", ",and top to bottom"}, 0, 5);
  expected.alignment = "right";
  expected.has_region_background = true;
  expected.region_background_argb = kBlack;
  for (auto& run : expected.runs) {
    run.foreground_argb = kWhite;
    run.has_foreground_color = true;
  }
  ExpectW3cTextFrame("caption_w3c_imsc_text_writing_mode_rltb", {expected},
                     W3cVectorAt("WritingMode002", kFrameSeconds),
                     kFrameSeconds);
}

TEST_P(CaptionGoldenTest, W3cImscTextRegionPadding) {
  constexpr double kFrameSeconds = 0.5;
  constexpr double kRootWidth = 320;
  constexpr double kRootHeight = 240;
  constexpr double kRegionWidth = 200;
  constexpr double kRegionHeight = 100;
  constexpr double kPadding = 20;
  constexpr double kCellRows = 15;
  constexpr double kRegionFontScale = 0.7;
  constexpr double kPercent = 100;
  constexpr std::uint32_t kBlue = 0xFF0000FF;
  constexpr std::uint32_t kGreen = 0xFF008000;
  TextCue expected =
      W3cRegionCue({"All the edges are padded", "by 20 pixels."}, 0, 10);
  expected.position = kPadding / kRootWidth * kPercent;
  expected.line = kPadding / kRootHeight * kPercent;
  expected.size = (kRegionWidth - (2 * kPadding)) / kRootWidth * kPercent;
  expected.font_size_basis_height = kPercent;
  expected.has_region_background = true;
  expected.region_background_argb = kBlue;
  expected.region_width_percent = kRegionWidth / kRootWidth * kPercent;
  expected.region_height_percent = kRegionHeight / kRootHeight * kPercent;
  for (auto& run : expected.runs) {
    run.font_size = kRegionFontScale * kPercent / kCellRows;
    run.background_argb = kGreen;
    run.has_background_color = true;
  }
  ExpectW3cTextFrame("caption_w3c_imsc_text_region_padding", {expected},
                     W3cVectorAt("Padding001", kFrameSeconds), kFrameSeconds);
}

TEST_P(CaptionGoldenTest, W3cImscImagePlacementAndExpiry) {
  const std::string document = Fixture("altText1.ttml", LUX_W3C_IMSC_DIR);
  umbra::text::TtmlParserOptions options;
  options.images.emplace("altText1-img.png",
                         Fixture("w3c_altText1.png", LUX_W3C_PNG_DIR));
  auto parsed = umbra::text::ParseTtml(document, options);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->bitmap_cues.size(), 1U);
  auto track = NewTrack(TextTrackKind::kSubtitles);
  ASSERT_TRUE(track->AddBitmapCue(std::move(parsed->bitmap_cues.front())));

  testing::RigOptions viewport;
  viewport.width = 320;
  viewport.height = 240;
  auto rig = MakeRig(viewport);
  if (rig == nullptr) {
    return;
  }
  testing::Playing(rig->harness);
  constexpr std::int64_t kControlsHideMillis = 3500;
  rig->harness.AdvanceMillis(kControlsHideMillis);

  constexpr double kBeforeSeconds = 0.5;
  constexpr double kShownSeconds = 1.0;
  constexpr double kEndSeconds = 9.0;
  constexpr std::int64_t kMicrosPerSecond = 1'000'000;
  const auto before = track->ActiveBitmapCues(kBeforeSeconds);
  EXPECT_TRUE(before.empty());
  rig->ui->SetCaptionBitmaps(before);
  rig->ui->SetCaptionCues(
      {}, static_cast<std::int64_t>(kBeforeSeconds * kMicrosPerSecond));
  testing::ExpectGolden("caption_w3c_imsc_image_clear", rig->Render());

  auto active = track->ActiveBitmapCues(kShownSeconds);
  ASSERT_EQ(active.size(), 1U);
  rig->ui->SetCaptionBitmaps(std::move(active));
  rig->ui->SetCaptionCues(
      {}, static_cast<std::int64_t>(kShownSeconds * kMicrosPerSecond));
  testing::ExpectGolden("caption_w3c_imsc_image", rig->Render());

  auto expired = track->ActiveBitmapCues(kEndSeconds);
  EXPECT_TRUE(expired.empty());
  rig->ui->SetCaptionBitmaps(std::move(expired));
  rig->ui->SetCaptionCues(
      {}, static_cast<std::int64_t>(kEndSeconds * kMicrosPerSecond));
  testing::ExpectGolden("caption_w3c_imsc_image_clear", rig->Render(),
                        "-expired");
}

struct AspectVector {
  const char* name;
  const char* picture;
  double aspect;
  std::int32_t width;
  std::int32_t height;
};

struct PictureRect {
  double x = 0;
  double y = 0;
  double width = 0;
  double height = 0;
};

PictureRect RootContainerIn(double viewport_width, double viewport_height,
                            double aspect) {
  if (aspect <= 0) {
    return {.x = 0, .y = 0, .width = viewport_width, .height = viewport_height};
  }
  double width = viewport_height * aspect;
  double height = viewport_height;
  if (width > viewport_width) {
    width = viewport_width;
    height = viewport_width / aspect;
  }
  return {.x = (viewport_width - width) / 2,
          .y = (viewport_height - height) / 2,
          .width = width,
          .height = height};
}

std::uint8_t BilinearChannel(const std::string& rgba, std::int32_t width,
                             std::int32_t height, double x, double y,
                             std::size_t channel) {
  const auto clamp = [](double value, std::int32_t size) {
    return std::clamp(static_cast<std::int32_t>(std::floor(value)), 0,
                      size - 1);
  };
  const std::int32_t left = clamp(x, width);
  const std::int32_t top = clamp(y, height);
  const std::int32_t right = std::min(left + 1, width - 1);
  const std::int32_t bottom = std::min(top + 1, height - 1);
  const double across = std::clamp(x - std::floor(x), 0.0, 1.0);
  const double down = std::clamp(y - std::floor(y), 0.0, 1.0);
  const auto at = [&](std::int32_t column, std::int32_t row) {
    return static_cast<double>(
        static_cast<std::uint8_t>(rgba[(((static_cast<std::size_t>(row) *
                                          static_cast<std::size_t>(width)) +
                                         static_cast<std::size_t>(column)) *
                                        4) +
                                       channel]));
  };
  const double upper =
      (at(left, top) * (1 - across)) + (at(right, top) * across);
  const double lower =
      (at(left, bottom) * (1 - across)) + (at(right, bottom) * across);
  return static_cast<std::uint8_t>(
      std::lround((upper * (1 - down)) + (lower * down)));
}

penumbra::desktop::RgbaImage PaintPicture(penumbra::desktop::RgbaImage frame,
                                          const std::string& rgba,
                                          std::int32_t picture_width,
                                          std::int32_t picture_height,
                                          const PictureRect& target) {
  const auto first_column = static_cast<std::int32_t>(std::lround(target.x));
  const auto first_row = static_cast<std::int32_t>(std::lround(target.y));
  const auto columns = static_cast<std::int32_t>(std::lround(target.width));
  const auto rows = static_cast<std::int32_t>(std::lround(target.height));
  const double scale_x = static_cast<double>(picture_width) / target.width;
  const double scale_y = static_cast<double>(picture_height) / target.height;
  for (std::int32_t row = 0; row < rows; ++row) {
    for (std::int32_t column = 0; column < columns; ++column) {
      const double source_x = ((column + 0.5) * scale_x) - 0.5;
      const double source_y = ((row + 0.5) * scale_y) - 0.5;
      const std::size_t index =
          ((static_cast<std::size_t>(first_row + row) *
            static_cast<std::size_t>(frame.size.width)) +
           static_cast<std::size_t>(first_column + column)) *
          4;
      for (std::size_t channel = 0; channel < 3; ++channel) {
        frame.pixels.at(index + channel) = BilinearChannel(
            rgba, picture_width, picture_height, source_x, source_y, channel);
      }
    }
  }
  return frame;
}

void ExpectFrameMatches(const std::string& name,
                        const penumbra::desktop::RgbaImage& actual,
                        const penumbra::desktop::RgbaImage& expected) {
  ASSERT_EQ(actual.size.width, expected.size.width);
  ASSERT_EQ(actual.size.height, expected.size.height);
  const testing::Comparison result =
      testing::Compare(actual, expected, testing::kPerPixelThreshold);
  const bool within =
      result.exceeding_fraction <= testing::kExceedingFractionLimit &&
      result.mean_difference <= testing::kMeanLimit;
  if (!within) {
    testing::WriteFile(testing::ActualPath(name), testing::ToPng(actual));
    testing::WriteFile(testing::ActualPath(name + "-expected"),
                       testing::ToPng(expected));
    testing::WriteFile(testing::DiffPath(name),
                       testing::ToPng(testing::DiffImage(actual, expected)));
  }
  EXPECT_TRUE(within) << name << ": max " << result.max_difference << ", mean "
                      << result.mean_difference << ", exceeding "
                      << result.exceeding_fraction << "; actual image in "
                      << testing::ActualPath(name);
}

TEST_P(CaptionGoldenTest, W3cImscImageAspectRatioPlacement) {
  constexpr std::array<AspectVector, 5> kVectors{{
      {.name = "aspectRatio3",
       .picture = "w3c_aspectRatio3",
       .aspect = 4.0 / 3.0,
       .width = 320,
       .height = 120},
      {.name = "aspectRatio4",
       .picture = "w3c_aspectRatio4",
       .aspect = 16.0 / 9.0,
       .width = 320,
       .height = 90},
      {.name = "aspectRatio6",
       .picture = "w3c_aspectRatio6",
       .aspect = 0.0,
       .width = 320,
       .height = 120},
      {.name = "displayAspectRatio003",
       .picture = "w3c_aspectRatio3",
       .aspect = 4.0 / 3.0,
       .width = 320,
       .height = 120},
      {.name = "displayAspectRatio004",
       .picture = "w3c_aspectRatio4",
       .aspect = 16.0 / 9.0,
       .width = 320,
       .height = 90},
  }};
  constexpr double kClearSeconds = 0.5;
  constexpr double kShownSeconds = 1.0;
  constexpr std::int64_t kMicrosPerSecond = 1'000'000;
  constexpr std::int64_t kControlsHideMillis = 3500;
  for (const AspectVector& vector : kVectors) {
    SCOPED_TRACE(vector.name);
    const std::string name(vector.name);
    const std::string document = Fixture(name + ".ttml", LUX_W3C_IMSC_DIR);
    umbra::text::TtmlParserOptions options;
    options.images.emplace(
        name + "-img.png",
        Fixture(std::string(vector.picture) + ".png", LUX_W3C_PNG_DIR));
    auto parsed = umbra::text::ParseTtml(document, options);
    ASSERT_TRUE(parsed.ok()) << parsed.status();
    ASSERT_EQ(parsed->bitmap_cues.size(), 1U);
    const auto picture_width =
        static_cast<std::int32_t>(parsed->bitmap_cues.front().width);
    const auto picture_height =
        static_cast<std::int32_t>(parsed->bitmap_cues.front().height);
    auto track = NewTrack(TextTrackKind::kSubtitles);
    ASSERT_TRUE(track->AddBitmapCue(std::move(parsed->bitmap_cues.front())));

    testing::RigOptions viewport;
    viewport.width = vector.width;
    viewport.height = vector.height;
    auto rig = MakeRig(viewport);
    if (rig == nullptr) {
      return;
    }
    testing::Playing(rig->harness);
    rig->harness.AdvanceMillis(kControlsHideMillis);
    rig->ui->SetCaptionBitmaps({});
    rig->ui->SetCaptionCues(
        {}, static_cast<std::int64_t>(kClearSeconds * kMicrosPerSecond));
    const penumbra::desktop::RgbaImage clear = rig->Render();
    auto active = track->ActiveBitmapCues(kShownSeconds);
    ASSERT_EQ(active.size(), 1U);
    rig->ui->SetCaptionBitmaps(std::move(active));
    rig->ui->SetCaptionCues(
        {}, static_cast<std::int64_t>(kShownSeconds * kMicrosPerSecond));
    const penumbra::desktop::RgbaImage actual = rig->Render();

    const std::string rgba =
        Fixture(std::string(vector.picture) + ".rgba", LUX_W3C_PNG_DIR);
    ASSERT_EQ(rgba.size(), static_cast<std::size_t>(picture_width) *
                               static_cast<std::size_t>(picture_height) * 4);
    const PictureRect root =
        RootContainerIn(static_cast<double>(clear.size.width),
                        static_cast<double>(clear.size.height), vector.aspect);
    ExpectFrameMatches(
        "caption_w3c_imsc_" + name, actual,
        PaintPicture(clear, rgba, picture_width, picture_height, root));
  }
}

penumbra::desktop::RgbaImage CropPercent(
    const penumbra::desktop::RgbaImage& frame, double x, double y, double width,
    double height) {
  const auto pixels = [](double percent, std::int32_t size) {
    return static_cast<std::int32_t>(std::lround(percent * size / 100.0));
  };
  const std::int32_t left = pixels(x, frame.size.width);
  const std::int32_t top = pixels(y, frame.size.height);
  penumbra::desktop::RgbaImage crop;
  crop.size.width = pixels(width, frame.size.width);
  crop.size.height = pixels(height, frame.size.height);
  const std::size_t stride = static_cast<std::size_t>(frame.size.width) * 4;
  const std::size_t row_bytes = static_cast<std::size_t>(crop.size.width) * 4;
  crop.pixels.reserve(row_bytes * static_cast<std::size_t>(crop.size.height));
  for (std::int32_t row = 0; row < crop.size.height; ++row) {
    const std::size_t first = (static_cast<std::size_t>(top + row) * stride) +
                              (static_cast<std::size_t>(left) * 4);
    for (std::size_t byte = 0; byte < row_bytes; ++byte) {
      crop.pixels.push_back(frame.pixels.at(first + byte));
    }
  }
  return crop;
}

bool WithinTolerance(const penumbra::desktop::RgbaImage& actual,
                     const penumbra::desktop::RgbaImage& expected) {
  const testing::Comparison result =
      testing::Compare(actual, expected, testing::kPerPixelThreshold);
  return result.exceeding_fraction <= testing::kExceedingFractionLimit &&
         result.mean_difference <= testing::kMeanLimit;
}

TEST_P(CaptionGoldenTest, W3cImscImageInAuthoredRegion) {
  umbra::text::TtmlParserOptions options;
  options.images.emplace("image001-img.png",
                         Fixture("w3c_image001.png", LUX_W3C_PNG_DIR));
  auto parsed = umbra::text::ParseTtml(
      Fixture("image001.ttml", LUX_W3C_IMSC_DIR), options);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->bitmap_cues.size(), 1U);
  auto track = NewTrack(TextTrackKind::kSubtitles);
  ASSERT_TRUE(track->AddBitmapCue(std::move(parsed->bitmap_cues.front())));

  testing::RigOptions viewport;
  viewport.width = 480;
  viewport.height = 360;
  auto rig = MakeRig(viewport);
  if (rig == nullptr) {
    return;
  }
  testing::Playing(rig->harness);
  constexpr std::int64_t kControlsHideMillis = 3500;
  rig->harness.AdvanceMillis(kControlsHideMillis);
  constexpr double kShownSeconds = 0.5;
  constexpr double kEndSeconds = 1.0;
  constexpr std::int64_t kMicrosPerSecond = 1'000'000;
  rig->ui->SetCaptionBitmaps({});
  rig->ui->SetCaptionCues(
      {}, static_cast<std::int64_t>(kShownSeconds * kMicrosPerSecond));
  const penumbra::desktop::RgbaImage clear = rig->Render();
  auto active = track->ActiveBitmapCues(kShownSeconds);
  ASSERT_EQ(active.size(), 1U);
  rig->ui->SetCaptionBitmaps(std::move(active));
  const penumbra::desktop::RgbaImage actual = rig->Render();

  constexpr double kRootWidth = 1920;
  constexpr double kRootHeight = 1080;
  constexpr std::int32_t kPictureWidth = 640;
  constexpr std::int32_t kPictureHeight = 120;
  const std::string rgba = Fixture("w3c_image001.rgba", LUX_W3C_PNG_DIR);
  ASSERT_EQ(rgba.size(), static_cast<std::size_t>(kPictureWidth) *
                             static_cast<std::size_t>(kPictureHeight) * 4);
  const PictureRect root =
      RootContainerIn(static_cast<double>(clear.size.width),
                      static_cast<double>(clear.size.height), 16.0 / 9.0);
  const PictureRect region{.x = root.x + (640 / kRootWidth * root.width),
                           .y = root.y + (736 / kRootHeight * root.height),
                           .width = 640 / kRootWidth * root.width,
                           .height = 120 / kRootHeight * root.height};
  const penumbra::desktop::RgbaImage expected =
      PaintPicture(clear, rgba, kPictureWidth, kPictureHeight, region);
  EXPECT_FALSE(WithinTolerance(clear, expected));
  ExpectFrameMatches("caption_w3c_imsc_image001", actual, expected);

  auto expired = track->ActiveBitmapCues(kEndSeconds);
  EXPECT_TRUE(expired.empty());
  rig->ui->SetCaptionBitmaps(std::move(expired));
  rig->ui->SetCaptionCues(
      {}, static_cast<std::int64_t>(kEndSeconds * kMicrosPerSecond));
  ExpectFrameMatches("caption_w3c_imsc_image001_expired", rig->Render(), clear);
}

TEST_P(CaptionGoldenTest, W3cImscTextNestedRegions) {
  constexpr double kFrameSeconds = 0.5;
  constexpr double kImplicitEndSeconds = 10;
  constexpr double kRegionX = 16.7;
  constexpr double kRegionWidth = 66.7;
  constexpr double kRegionHeight = 20;
  constexpr std::uint32_t kBlack = 0xFF000000;
  constexpr std::uint32_t kBlue = 0xFF0000FF;
  constexpr std::uint32_t kWhite = 0xFFFFFFFF;
  struct NestedRegion {
    const char* id;
    const char* text;
    double y;
    std::uint32_t background;
  };
  constexpr std::array<NestedRegion, 2> kRegions{{
      {.id = "r1", .text = "Bottom Region", .y = 60, .background = kBlack},
      {.id = "r2", .text = "Top Region", .y = 20, .background = kBlue},
  }};

  std::vector<TextCue> reference;
  for (const NestedRegion& region : kRegions) {
    TextCue cue = W3cRegionCue({region.text}, 0, kImplicitEndSeconds);
    cue.region = region.id;
    cue.position = kRegionX;
    cue.size = kRegionWidth;
    cue.line = region.y + kRegionHeight;
    cue.line_alignment = "end";
    cue.region_x_percent = kRegionX;
    cue.region_y_percent = region.y;
    cue.region_width_percent = kRegionWidth;
    cue.region_height_percent = kRegionHeight;
    cue.has_region_background = true;
    cue.region_background_argb = region.background;
    cue.runs.front().foreground_argb = kWhite;
    cue.runs.front().has_foreground_color = true;
    reference.push_back(std::move(cue));
  }

  umbra::text::TtmlParserOptions options;
  options.implicit_end = kImplicitEndSeconds;
  auto parsed = umbra::text::ParseTtml(
      Fixture("nested-region-001.ttml", LUX_W3C_IMSC_DIR), options);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->text_cues.size(), kRegions.size());
  for (const NestedRegion& region : kRegions) {
    const auto cue =
        std::ranges::find_if(parsed->text_cues, [&](const TextCue& candidate) {
          return candidate.region == region.id;
        });
    ASSERT_NE(cue, parsed->text_cues.end()) << region.id;
    std::string text;
    for (const auto& run : cue->runs) {
      text += run.text;
    }
    EXPECT_EQ(text, region.text);
  }

  const auto clear = RenderWithoutControls({}, kFrameSeconds);
  if (!clear.has_value()) {
    return;
  }
  const auto expected = RenderWithoutControls(reference, kFrameSeconds);
  ASSERT_TRUE(expected.has_value());
  const auto actual =
      RenderWithoutControls(std::move(parsed->text_cues), kFrameSeconds);
  ASSERT_TRUE(actual.has_value());
  EXPECT_FALSE(WithinTolerance(*clear, *expected));
  ExpectFrameMatches("caption_w3c_imsc_nested_region", *actual, *expected);

  for (std::size_t index = 0; index < kRegions.size(); ++index) {
    const NestedRegion& region = kRegions.at(index);
    SCOPED_TRACE(region.id);
    const auto crop = [&](const penumbra::desktop::RgbaImage& frame) {
      return CropPercent(frame, kRegionX, region.y, kRegionWidth,
                         kRegionHeight);
    };
    std::vector<TextCue> unlabelled = reference;
    unlabelled.at(index).runs.front().text = " ";
    const auto without_label =
        RenderWithoutControls(std::move(unlabelled), kFrameSeconds);
    ASSERT_TRUE(without_label.has_value());
    EXPECT_FALSE(WithinTolerance(crop(*without_label), crop(*expected)));
    ExpectFrameMatches(
        std::string("caption_w3c_imsc_nested_region_") + region.id,
        crop(*actual), crop(*expected));
  }
}

constexpr double kW3cStylingSeconds = 0.5;
constexpr std::uint32_t kW3cBlack = 0xFF000000;
constexpr std::uint32_t kW3cWhite = 0xFFFFFFFF;
constexpr std::uint32_t kW3cRed = 0xFFFF0000;
constexpr std::uint32_t kW3cGreen = 0xFF008000;
constexpr std::uint32_t kW3cBlue = 0xFF0000FF;

std::vector<TextCue> W3cParagraph(std::string_view text) {
  return W3cCuesAt(
      W3cBody(R"(<p begin="0s" end="10s">)" + std::string(text) + "</p>"),
      kW3cStylingSeconds);
}

std::vector<TextCue> WithRuns(
    std::vector<TextCue> cues,
    const std::function<void(umbra::player::StyledTextRun&)>& change) {
  for (TextCue& cue : cues) {
    for (auto& run : cue.runs) {
      change(run);
    }
  }
  return cues;
}

std::vector<TextCue> ReplaceRuns(
    std::vector<TextCue> cues, std::vector<umbra::player::StyledTextRun> runs) {
  EXPECT_EQ(cues.size(), 1U);
  if (!cues.empty()) {
    cues.front().runs = std::move(runs);
  }
  return cues;
}

void Foreground(umbra::player::StyledTextRun& run, std::uint32_t argb) {
  run.foreground_argb = argb;
  run.has_foreground_color = true;
}

void Background(umbra::player::StyledTextRun& run, std::uint32_t argb) {
  run.background_argb = argb;
  run.has_background_color = true;
}

TextCue W3cFrameRegionCue(std::vector<std::string> lines,
                          std::uint32_t background, double extent) {
  TextCue cue = W3cRegionCue(std::move(lines), 0, 10);
  cue.size = extent;
  cue.region_width_percent = extent;
  cue.region_height_percent = extent;
  cue.has_region_background = true;
  cue.region_background_argb = background;
  for (auto& run : cue.runs) {
    Foreground(run, kW3cWhite);
  }
  return cue;
}

std::unique_ptr<Rig> HideControls(std::unique_ptr<Rig> rig) {
  constexpr std::int64_t kControlsHideMillis = 3500;
  if (rig != nullptr) {
    rig->harness.AdvanceMillis(kControlsHideMillis);
  }
  return rig;
}

penumbra::desktop::RgbaImage RenderCues(Rig& rig, std::vector<TextCue> cues,
                                        double seconds) {
  rig.ui->SetCaptionCues(std::move(cues),
                         static_cast<std::int64_t>(seconds * 1.0e6));
  return rig.Render();
}

penumbra::desktop::RgbaImage CropPixels(
    const penumbra::desktop::RgbaImage& frame, const PictureRect& rect) {
  const double width = frame.size.width;
  const double height = frame.size.height;
  return CropPercent(frame, rect.x * 100.0 / width, rect.y * 100.0 / height,
                     rect.width * 100.0 / width, rect.height * 100.0 / height);
}

PictureRect PaintedBounds(
    const penumbra::desktop::RgbaImage& clear,
    std::initializer_list<const penumbra::desktop::RgbaImage*> frames) {
  std::int32_t left = clear.size.width;
  std::int32_t top = clear.size.height;
  std::int32_t right = 0;
  std::int32_t bottom = 0;
  for (const penumbra::desktop::RgbaImage* frame : frames) {
    for (std::int32_t y = 0; y < clear.size.height; ++y) {
      for (std::int32_t x = 0; x < clear.size.width; ++x) {
        const std::size_t first =
            ((static_cast<std::size_t>(y) *
              static_cast<std::size_t>(clear.size.width)) +
             static_cast<std::size_t>(x)) *
            4;
        bool painted = false;
        for (std::size_t byte = first; byte < first + 4; ++byte) {
          painted = painted || frame->pixels.at(byte) != clear.pixels.at(byte);
        }
        if (painted) {
          left = std::min(left, x);
          top = std::min(top, y);
          right = std::max(right, x + 1);
          bottom = std::max(bottom, y + 1);
        }
      }
    }
  }
  return {.x = static_cast<double>(left),
          .y = static_cast<double>(top),
          .width = static_cast<double>(std::max(right - left, 0)),
          .height = static_cast<double>(std::max(bottom - top, 0))};
}

void ExpectW3cPropertyFrame(Rig& rig, const std::string& name,
                            const std::vector<TextCue>& reference,
                            const std::vector<TextCue>& mishandled,
                            const std::vector<TextCue>& player) {
  SCOPED_TRACE(name);
  ASSERT_FALSE(reference.empty());
  ASSERT_FALSE(player.empty());
  const auto clear = RenderCues(rig, {}, kW3cStylingSeconds);
  const auto expected = RenderCues(rig, reference, kW3cStylingSeconds);
  const auto wrong = RenderCues(rig, mishandled, kW3cStylingSeconds);
  const auto actual = RenderCues(rig, player, kW3cStylingSeconds);
  const PictureRect painted = PaintedBounds(clear, {&expected, &wrong});
  ASSERT_GT(painted.width, 0);
  ASSERT_GT(painted.height, 0);
  EXPECT_FALSE(WithinTolerance(CropPixels(wrong, painted),
                               CropPixels(expected, painted)));
  testing::ExpectGolden(name, expected);
  testing::ExpectGolden(name, actual, "-player");
  ExpectFrameMatches(name + "_painted", CropPixels(actual, painted),
                     CropPixels(expected, painted));
}

TEST_P(CaptionGoldenTest, W3cImscTextColour) {
  auto rig = HideControls(CaptionRig({}, kW3cStylingSeconds));
  if (rig == nullptr) {
    return;
  }
  const auto plain = W3cParagraph("This text must be red.");
  ExpectW3cPropertyFrame(
      *rig, "caption_w3c_imsc_text_color",
      WithRuns(plain, [](auto& run) { Foreground(run, kW3cRed); }), plain,
      W3cVectorAt("Color001", kW3cStylingSeconds));
}

TEST_P(CaptionGoldenTest, W3cImscTextBackgroundColour) {
  auto rig = HideControls(CaptionRig({}, kW3cStylingSeconds));
  if (rig == nullptr) {
    return;
  }
  const auto plain = W3cParagraph("The background is green.");
  ExpectW3cPropertyFrame(
      *rig, "caption_w3c_imsc_text_background_color",
      WithRuns(plain, [](auto& run) { Background(run, kW3cGreen); }), plain,
      W3cVectorAt("BackgroundColor001", kW3cStylingSeconds));
}

TEST_P(CaptionGoldenTest, W3cImscTextAlignRight) {
  auto rig = HideControls(CaptionRig({}, kW3cStylingSeconds));
  if (rig == nullptr) {
    return;
  }
  const auto plain = W3cParagraph("This caption is on the right.");
  std::vector<TextCue> reference = plain;
  for (TextCue& cue : reference) {
    cue.alignment = "right";
    cue.position = 0;
    cue.position_alignment = "line-left";
  }
  ExpectW3cPropertyFrame(*rig, "caption_w3c_imsc_text_align", reference, plain,
                         W3cVectorAt("TextAlign001", kW3cStylingSeconds));
}

TEST_P(CaptionGoldenTest, W3cImscTextDirectionLeftToRight) {
  auto rig = HideControls(CaptionRig({}, kW3cStylingSeconds));
  if (rig == nullptr) {
    return;
  }
  const auto plain = W3cParagraph("This text is displayed left to right.");
  std::vector<TextCue> right_to_left = plain;
  for (TextCue& cue : right_to_left) {
    cue.right_to_left = true;
    cue.alignment = "right";
  }
  ExpectW3cPropertyFrame(*rig, "caption_w3c_imsc_text_direction", plain,
                         right_to_left,
                         W3cVectorAt("Direction001", kW3cStylingSeconds));
}

TEST_P(CaptionGoldenTest, W3cImscTextDisplayAuto) {
  auto rig = HideControls(CaptionRig({}, kW3cStylingSeconds));
  if (rig == nullptr) {
    return;
  }
  ExpectW3cPropertyFrame(*rig, "caption_w3c_imsc_text_display",
                         W3cParagraph("This text is displayed."), {},
                         W3cVectorAt("Display001", kW3cStylingSeconds));
}

TEST_P(CaptionGoldenTest, W3cImscTextVisibilityVisible) {
  auto rig = HideControls(CaptionRig({}, kW3cStylingSeconds));
  if (rig == nullptr) {
    return;
  }
  ExpectW3cPropertyFrame(*rig, "caption_w3c_imsc_text_visibility",
                         W3cParagraph("This text is visible."), {},
                         W3cVectorAt("Visibility001", kW3cStylingSeconds));
}

TEST_P(CaptionGoldenTest, W3cImscTextOpacityFull) {
  constexpr std::uint32_t kHalfRed = 0x80FF0000;
  constexpr std::uint32_t kHalfWhite = 0x80FFFFFF;
  auto rig = HideControls(CaptionRig({}, kW3cStylingSeconds));
  if (rig == nullptr) {
    return;
  }
  const TextCue opaque = W3cFrameRegionCue(
      {"This region and text have an opacity of 1.00 (100% opaque)."}, kW3cRed,
      100);
  TextCue translucent = opaque;
  translucent.region_background_argb = kHalfRed;
  for (auto& run : translucent.runs) {
    Foreground(run, kHalfWhite);
  }
  ExpectW3cPropertyFrame(*rig, "caption_w3c_imsc_text_opacity", {opaque},
                         {translucent},
                         W3cVectorAt("Opacity001", kW3cStylingSeconds));
}

TEST_P(CaptionGoldenTest, W3cImscTextFontFamily) {
  auto rig = HideControls(CaptionRig({}, kW3cStylingSeconds));
  if (rig == nullptr) {
    return;
  }
  ASSERT_TRUE(
      rig->ui
          ->SetSystemFontProvider(std::make_shared<testing::FakeSystemFonts>(
              std::vector<penumbra::SystemFont>{},
              testing::FakeSystemFonts::GenericFonts{
                  {penumbra::GenericFontFamily::kMonospace,
                   {testing::FixtureSystemFont(
                       std::string(LUX_UI_CAPTION_FIXTURE_DIR) +
                           "/noto_sans_mono_subset.ttf",
                       "NotoSansMono-Regular")}}}))
          .ok());
  const auto plain =
      W3cParagraph("The last words must be using a monospace font.");
  auto monospace = W3cRun("using a monospace font");
  monospace.font_family = "monospace";
  ExpectW3cPropertyFrame(
      *rig, "caption_w3c_imsc_text_font_family",
      ReplaceRuns(plain,
                  {W3cRun("The last words must be "), monospace, W3cRun(".")}),
      plain, W3cVectorAt("FontFamily001", kW3cStylingSeconds));
}

TEST_P(CaptionGoldenTest, W3cImscTextFontSize) {
  constexpr double kRootHeight = 480;
  constexpr double kAuthoredPixels = 24;
  testing::RigOptions viewport;
  viewport.width = 640;
  viewport.height = static_cast<std::int32_t>(kRootHeight);
  auto rig = MakeRig(viewport);
  if (rig == nullptr) {
    return;
  }
  testing::Playing(rig->harness);
  rig = HideControls(std::move(rig));
  const auto plain = W3cParagraph("The last word must be in 24px.");
  std::vector<TextCue> reference = ReplaceRuns(
      plain,
      {W3cRun("The last word must be in "), W3cRun("24px"), W3cRun(".")});
  for (TextCue& cue : reference) {
    cue.font_size_basis_height = 100;
    cue.runs.at(1).font_size = kAuthoredPixels / kRootHeight * 100;
  }
  ExpectW3cPropertyFrame(*rig, "caption_w3c_imsc_text_font_size", reference,
                         plain, W3cVectorAt("FontSize001", kW3cStylingSeconds));
}

TEST_P(CaptionGoldenTest, W3cImscTextFontStyle) {
  auto rig = HideControls(CaptionRig({}, kW3cStylingSeconds));
  if (rig == nullptr) {
    return;
  }
  const auto plain = W3cParagraph("The last words must not be italic.");
  auto first = W3cRun("The last words must ");
  first.italic = true;
  auto last = W3cRun(".");
  last.italic = true;
  ExpectW3cPropertyFrame(
      *rig, "caption_w3c_imsc_text_font_style",
      ReplaceRuns(plain, {first, W3cRun("not be italic"), last}), plain,
      W3cVectorAt("FontStyle001", kW3cStylingSeconds));
}

TEST_P(CaptionGoldenTest, W3cImscTextFontWeight) {
  auto rig = HideControls(CaptionRig({}, kW3cStylingSeconds));
  if (rig == nullptr) {
    return;
  }
  const auto plain = W3cParagraph("The last words must not be bold.");
  auto first = W3cRun("The last words must ");
  first.bold = true;
  auto last = W3cRun(".");
  last.bold = true;
  ExpectW3cPropertyFrame(
      *rig, "caption_w3c_imsc_text_font_weight",
      ReplaceRuns(plain, {first, W3cRun("not be bold"), last}), plain,
      W3cVectorAt("FontWeight001", kW3cStylingSeconds));
}

TEST_P(CaptionGoldenTest, W3cImscTextCellResolution) {
  constexpr double kAuthoredRows = 10;
  constexpr double kDefaultRows = 15;
  constexpr double kInset = 10;
  constexpr double kExtent = 80;
  auto rig = HideControls(CaptionRig({}, kW3cStylingSeconds));
  if (rig == nullptr) {
    return;
  }
  TextCue expected = W3cRegionCue({"One line Subtitle."}, 0, 10);
  expected.region = "bottom";
  expected.alignment = "center";
  expected.position = kInset;
  expected.size = kExtent;
  expected.line = kInset + kExtent;
  expected.line_alignment = "end";
  expected.region_x_percent = kInset;
  expected.region_y_percent = kInset;
  expected.region_width_percent = kExtent;
  expected.region_height_percent = kExtent;
  expected.font_size_basis_height = 100;
  expected.runs.front().font_size = 100 / kAuthoredRows;
  Foreground(expected.runs.front(), kW3cWhite);
  Background(expected.runs.front(), kW3cBlack);
  TextCue default_grid = expected;
  default_grid.runs.front().font_size = 100 / kDefaultRows;
  ExpectW3cPropertyFrame(*rig, "caption_w3c_imsc_text_cell_resolution",
                         {expected}, {default_grid},
                         W3cVectorAt("cellresolution-001", kW3cStylingSeconds));
}

TEST_P(CaptionGoldenTest, W3cImscTextExtent) {
  auto rig = HideControls(CaptionRig({}, kW3cStylingSeconds));
  if (rig == nullptr) {
    return;
  }
  const std::vector<std::string> lines = {
      "The extent of this region has",
      "the same dimensions as the root container."};
  ExpectW3cPropertyFrame(*rig, "caption_w3c_imsc_text_extent",
                         {W3cFrameRegionCue(lines, kW3cBlue, 100)},
                         {W3cFrameRegionCue(lines, kW3cBlue, 50)},
                         W3cVectorAt("Extent001", kW3cStylingSeconds));
}

TEST_P(CaptionGoldenTest, W3cImscTextRootContainerRelativeLengths) {
  auto rig = HideControls(CaptionRig({}, kW3cStylingSeconds));
  if (rig == nullptr) {
    return;
  }
  const std::vector<std::string> lines = {R"(tts:extent="50rw 50rh")"};
  ExpectW3cPropertyFrame(
      *rig, "caption_w3c_imsc_text_root_relative_extent",
      {W3cFrameRegionCue(lines, kW3cBlack, 50)},
      {W3cFrameRegionCue(lines, kW3cBlack, 100)},
      W3cVectorAt("lengthRootContainerRelative001", kW3cStylingSeconds));
}

struct PositionedRegion {
  const char* text;
  double x;
  double y;
};

constexpr std::array<PositionedRegion, 62> kW3cPositions{{
    {.text = "center", .x = 20, .y = 40},
    {.text = "left", .x = 0, .y = 40},
    {.text = "right", .x = 40, .y = 40},
    {.text = "top", .x = 20, .y = 0},
    {.text = "bottom", .x = 20, .y = 80},
    {.text = "25%", .x = 10, .y = 40},
    {.text = "bottom center", .x = 20, .y = 80},
    {.text = "bottom left", .x = 0, .y = 80},
    {.text = "bottom right", .x = 40, .y = 80},
    {.text = "center center", .x = 20, .y = 40},
    {.text = "center top", .x = 20, .y = 0},
    {.text = "center bottom", .x = 20, .y = 80},
    {.text = "center left", .x = 0, .y = 40},
    {.text = "center right", .x = 40, .y = 40},
    {.text = "center 25%", .x = 20, .y = 20},
    {.text = "left center", .x = 0, .y = 40},
    {.text = "left top", .x = 0, .y = 0},
    {.text = "left bottom", .x = 0, .y = 80},
    {.text = "left 25%", .x = 0, .y = 20},
    {.text = "right center", .x = 40, .y = 40},
    {.text = "right top", .x = 40, .y = 0},
    {.text = "right bottom", .x = 40, .y = 80},
    {.text = "right 25%", .x = 40, .y = 20},
    {.text = "top center", .x = 20, .y = 0},
    {.text = "top left", .x = 0, .y = 0},
    {.text = "top right", .x = 40, .y = 0},
    {.text = "25% center", .x = 10, .y = 40},
    {.text = "25% top", .x = 10, .y = 0},
    {.text = "25% bottom", .x = 10, .y = 80},
    {.text = "25% 25%", .x = 10, .y = 20},
    {.text = "bottom left 25%", .x = 10, .y = 80},
    {.text = "bottom right 25%", .x = 30, .y = 80},
    {.text = "bottom 25% center", .x = 20, .y = 60},
    {.text = "bottom 25% left", .x = 0, .y = 60},
    {.text = "bottom 25% right", .x = 40, .y = 60},
    {.text = "center bottom 25%", .x = 20, .y = 60},
    {.text = "center left 25%", .x = 10, .y = 40},
    {.text = "center right 25%", .x = 30, .y = 40},
    {.text = "center top 25%", .x = 20, .y = 20},
    {.text = "left bottom 25%", .x = 0, .y = 60},
    {.text = "left top 25%", .x = 0, .y = 20},
    {.text = "left 25% bottom", .x = 10, .y = 80},
    {.text = "left 25% center", .x = 10, .y = 40},
    {.text = "left 25% top", .x = 10, .y = 0},
    {.text = "right bottom 25%", .x = 40, .y = 60},
    {.text = "right top 25%", .x = 40, .y = 20},
    {.text = "right 25% bottom", .x = 30, .y = 80},
    {.text = "right 25% center", .x = 30, .y = 40},
    {.text = "right 25% top", .x = 30, .y = 0},
    {.text = "top left 25%", .x = 10, .y = 0},
    {.text = "top right 25%", .x = 30, .y = 0},
    {.text = "top 25% center", .x = 20, .y = 20},
    {.text = "top 25% left", .x = 0, .y = 20},
    {.text = "top 25% right", .x = 40, .y = 20},
    {.text = "bottom 25% left 25%", .x = 10, .y = 60},
    {.text = "bottom 25% right 25%", .x = 30, .y = 60},
    {.text = "left 25% bottom 25%", .x = 10, .y = 60},
    {.text = "right 25% bottom 25%", .x = 30, .y = 60},
    {.text = "top 25% left 25%", .x = 10, .y = 20},
    {.text = "top 25% right 25%", .x = 30, .y = 20},
    {.text = "left 25% top 25%", .x = 10, .y = 20},
    {.text = "right 25% top 25%", .x = 30, .y = 20},
}};

TEST_P(CaptionGoldenTest, W3cImscTextRegionPosition) {
  constexpr double kRegionWidth = 60;
  constexpr double kRegionHeight = 20;
  auto rig = HideControls(CaptionRig({}, kW3cStylingSeconds));
  if (rig == nullptr) {
    return;
  }
  auto track = NewTrack(TextTrackKind::kSubtitles);
  ASSERT_TRUE(umbra::player::internal::LoadTextTrackPayload(
      *track, Fixture("position001.ttml", LUX_W3C_IMSC_DIR), "", false));
  const auto placed = [](const PositionedRegion& region, double x, double y) {
    TextCue cue = W3cRegionCue({region.text}, 0, kW3cPositions.size());
    cue.alignment = "center";
    cue.position = x;
    cue.size = kRegionWidth;
    cue.line = y + (kRegionHeight / 2);
    cue.line_alignment = "center";
    cue.region_x_percent = x;
    cue.region_y_percent = y;
    cue.region_width_percent = kRegionWidth;
    cue.region_height_percent = kRegionHeight;
    cue.has_region_background = true;
    cue.region_background_argb = kW3cBlack;
    Foreground(cue.runs.front(), kW3cWhite);
    return cue;
  };
  const auto clear = RenderCues(*rig, {}, kW3cStylingSeconds);
  for (std::size_t index = 0; index < kW3cPositions.size(); ++index) {
    const PositionedRegion& region = kW3cPositions.at(index);
    SCOPED_TRACE(::testing::Message()
                 << "r" << index + 1 << " " << region.text);
    const double seconds = static_cast<double>(index) + kW3cStylingSeconds;
    const auto cues = ActiveAt(*track, seconds);
    ASSERT_EQ(cues.size(), 1U);
    ASSERT_EQ(cues.front().runs.size(), 1U);
    ASSERT_EQ(cues.front().runs.front().text, region.text);
    const auto expected =
        RenderCues(*rig, {placed(region, region.x, region.y)}, seconds);
    const auto actual = RenderCues(*rig, cues, seconds);
    EXPECT_FALSE(WithinTolerance(clear, expected));
    ExpectFrameMatches(
        "caption_w3c_imsc_position_r" + std::to_string(index + 1), actual,
        expected);
    if (region.x != 0 || region.y != 0) {
      const auto unmoved = RenderCues(*rig, {placed(region, 0, 0)}, seconds);
      EXPECT_FALSE(WithinTolerance(unmoved, expected));
    }
  }
}

TEST_P(CaptionGoldenTest, ImscImageFromMp4) {
  const std::string document = Fixture("imsc_image.ttml");
  for (const auto& [container, name] :
       {std::pair{Container::kProgressiveMp4, "mp4"},
        std::pair{Container::kFragmentedMp4, "fmp4"}}) {
    SCOPED_TRACE(name);
    auto tracks =
        umbra::player::internal::test::DecodeMp4Imsc(container, document);
    ASSERT_EQ(tracks.size(), 1U);
    ASSERT_TRUE(tracks.contains("stpp"));
    auto& decoded = tracks.at("stpp");
    ASSERT_TRUE(decoded.text_cues.empty());
    auto track = NewTrack(TextTrackKind::kSubtitles);
    for (auto& cue : decoded.bitmap_cues) {
      ASSERT_TRUE(track->AddBitmapCue(std::move(cue)));
    }
    ImscImageGolden(*track, std::string("-") + name);
  }
}

TEST_P(CaptionGoldenTest, ImscImageFromMp4Subsamples) {
  std::string document = Fixture("imsc_image.ttml");
  constexpr std::string_view kEmbeddedReference = "\"#stripes\"";
  const std::size_t reference = document.find(kEmbeddedReference);
  ASSERT_NE(reference, std::string::npos);
  document.replace(reference, kEmbeddedReference.size(),
                   "\"urn:mpeg:14496-30:subs:1\"");
  constexpr std::string_view kImageOpen = "encoding=\"Base64\">";
  const std::size_t encoded = document.find(kImageOpen) + kImageOpen.size();
  std::string image;
  ASSERT_TRUE(absl::Base64Unescape(
      std::string_view(document).substr(
          encoded, document.find("</smpte:image>") - encoded),
      &image));
  const std::size_t metadata = document.find("<metadata>");
  constexpr std::string_view kMetadataClose = "</metadata>";
  document.erase(metadata, document.find(kMetadataClose) +
                               kMetadataClose.size() - metadata);
  const std::string sample = document + image;
  for (const auto& [container, name] :
       {std::pair{Container::kProgressiveMp4, "mp4"},
        std::pair{Container::kFragmentedMp4, "fmp4"}}) {
    SCOPED_TRACE(name);
    auto tracks =
        umbra::player::internal::test::DecodeMp4Imsc(container, sample);
    ASSERT_EQ(tracks.size(), 1U);
    ASSERT_TRUE(tracks.contains("stpp"));
    auto track = NewTrack(TextTrackKind::kSubtitles);
    for (auto& cue : tracks.at("stpp").bitmap_cues) {
      ASSERT_TRUE(track->AddBitmapCue(std::move(cue)));
    }
    ImscImageGolden(*track, std::string("-") + name);
  }
}

TEST_P(CaptionGoldenTest, ImscTextRegionsAtFixedTimes) {
  auto track = NewTrack(TextTrackKind::kSubtitles);
  ASSERT_TRUE(umbra::player::internal::LoadTextTrackPayload(
      *track, Fixture("imsc_regions.ttml"), "", false));
  constexpr double kBothRegionsSeconds = 1.5;
  auto both = ActiveAt(*track, kBothRegionsSeconds);
  ASSERT_EQ(both.size(), 2U);
  Golden("caption_imsc_text_regions", std::move(both), kBothRegionsSeconds);
  constexpr double kLowerRegionSeconds = 2.5;
  auto lower = ActiveAt(*track, kLowerRegionSeconds);
  ASSERT_EQ(lower.size(), 1U);
  EXPECT_EQ(lower.front().region, "lower");
  Golden("caption_imsc_text_lower_region", std::move(lower),
         kLowerRegionSeconds);
  EXPECT_TRUE(ActiveAt(*track, 3.5).empty());
}

TEST_P(CaptionGoldenTest, ImscTextFromMp4) {
  const std::string document = Fixture("imsc_text.ttml");
  for (const auto& [container, name] :
       {std::pair{Container::kProgressiveMp4, "progressive MP4"},
        std::pair{Container::kFragmentedMp4, "fragmented MP4"}}) {
    SCOPED_TRACE(name);
    auto tracks =
        umbra::player::internal::test::DecodeMp4Imsc(container, document);
    ASSERT_EQ(tracks.size(), 1U);
    ASSERT_TRUE(tracks.contains("stpp"));
    auto& cues = tracks.at("stpp").text_cues;
    ASSERT_EQ(cues.size(), 2U);
    auto track = NewTrack(TextTrackKind::kSubtitles);
    for (auto& cue : cues) {
      ASSERT_TRUE(track->AddCue(std::move(cue)));
    }
    auto first = ActiveAt(*track, 0.0);
    ASSERT_EQ(first.size(), 1U);
    const auto& runs = first.front().runs;
    ASSERT_EQ(runs.size(), 2U);
    EXPECT_EQ(runs[0].text, "IMSC");
    EXPECT_FALSE(runs[0].underline);
    EXPECT_EQ(runs[1].text, " text profile");
    EXPECT_TRUE(runs[1].underline);
    Golden("caption_imsc_text_mp4", std::move(first), 0.0);
    EXPECT_EQ(ActiveAt(*track, 1.999).size(), 1U);
    EXPECT_TRUE(ActiveAt(*track, 2.0).empty());
    EXPECT_TRUE(ActiveAt(*track, 2.999).empty());
    auto second = ActiveAt(*track, 3.0);
    ASSERT_EQ(second.size(), 1U);
    ASSERT_EQ(second.front().runs.size(), 1U);
    EXPECT_EQ(second.front().runs.front().text, "Second cue");
    Golden("caption_imsc_text_mp4_second", std::move(second), 3.0);
    EXPECT_EQ(ActiveAt(*track, 3.999).size(), 1U);
    EXPECT_TRUE(ActiveAt(*track, 4.0).empty());
  }
}

TEST_P(CaptionGoldenTest, AssSubset) {
  PayloadGolden("caption_ass_subset", "subset.ass");
}

TEST_P(CaptionGoldenTest, AssUnderlineStyleAndOverrides) {
  PayloadGolden("caption_ass_underline", "underline.ass");
}

TEST_P(CaptionGoldenTest, AssBoldAndItalicRuns) {
  PayloadGolden("caption_ass_emphasis", "emphasis.ass");
}

TEST_P(CaptionGoldenTest, AssFromMatroska) {
  auto tracks = umbra::player::internal::test::DecodeMatroskaAss();
  ASSERT_EQ(tracks.size(), 1U);
  ASSERT_TRUE(tracks.contains("ass"));
  auto& cues = tracks.at("ass");
  ASSERT_EQ(cues.size(), 2U);

  auto track = NewTrack(TextTrackKind::kSubtitles);
  for (auto& cue : cues) {
    ASSERT_TRUE(track->AddCue(std::move(cue)));
  }
  EXPECT_TRUE(ActiveAt(*track, 1.249).empty());
  const auto first = ActiveAt(*track, 1.25);
  ASSERT_EQ(first.size(), 1U);
  EXPECT_EQ(first.front().id, 43U);
  ASSERT_EQ(first.front().runs.size(), 1U);
  EXPECT_EQ(first.front().runs.front().text, "Hello, Matroska");
  EXPECT_EQ(ActiveAt(*track, 1.749).size(), 1U);

  constexpr double kOverlapSeconds = 1.75;
  auto overlapping = ActiveAt(*track, kOverlapSeconds);
  ASSERT_EQ(overlapping.size(), 2U);
  EXPECT_EQ(overlapping.back().id, 44U);
  ASSERT_EQ(overlapping.back().runs.size(), 1U);
  EXPECT_EQ(overlapping.back().runs.front().text, "Second dialogue");
  Golden("caption_matroska_ass", std::move(overlapping), kOverlapSeconds);

  EXPECT_EQ(ActiveAt(*track, 1.999).size(), 2U);
  const auto remaining = ActiveAt(*track, 2.0);
  ASSERT_EQ(remaining.size(), 1U);
  EXPECT_EQ(remaining.front().id, 44U);
  EXPECT_EQ(ActiveAt(*track, 2.499).size(), 1U);
  EXPECT_TRUE(ActiveAt(*track, 2.5).empty());
}

TEST_P(CaptionGoldenTest, AssPlacementAndOverrides) {
  auto track = NewTrack(TextTrackKind::kSubtitles);
  ASSERT_TRUE(umbra::player::internal::LoadTextTrackPayload(
      *track, Fixture("placement.ass"), "", false, 0.0));
  auto active = ActiveAt(*track, kPresentationOffsetSeconds);
  ASSERT_EQ(active.size(), 2U);
  ASSERT_EQ(active.front().runs.size(), 1U);
  EXPECT_EQ(active.front().runs.front().text,
            "Event margin\nSecond\xC2\xA0line");
  Golden("caption_ass_placement", std::move(active),
         kPresentationOffsetSeconds);
}

TEST_P(CaptionGoldenTest, AssMixedDirectionStyledRuns) {
  auto track = NewTrack(TextTrackKind::kSubtitles);
  ASSERT_TRUE(umbra::player::internal::LoadTextTrackPayload(
      *track, Fixture("mixed_direction.ass"), "", false));
  auto active = ActiveAt(*track, kPresentationOffsetSeconds);
  ASSERT_EQ(active.size(), 2U);
  auto rig = CaptionRig(std::move(active), kPresentationOffsetSeconds);
  if (rig == nullptr) {
    return;
  }
  const auto font = testing::ReadFile(LUX_UI_FONT_COLLECTION);
  ASSERT_TRUE(font.has_value());
  rig->ui->SetCaptionFonts(
      std::make_shared<const std::vector<penumbra::SharedBytes>>(std::vector{
          penumbra::SharedBytes::Adopt({font->begin(), font->end()})}));
  testing::ExpectGolden("caption_ass_mixed_direction", rig->Render());
}

TEST_P(CaptionGoldenTest, AssJapaneseCaption) {
  auto track = NewTrack(TextTrackKind::kSubtitles);
  ASSERT_TRUE(umbra::player::internal::LoadTextTrackPayload(
      *track, Fixture("japanese.ass"), "", false));
  auto active = ActiveAt(*track, kPresentationOffsetSeconds);
  ASSERT_EQ(active.size(), 1U);
  ASSERT_EQ(active.front().runs.size(), 1U);
  EXPECT_EQ(active.front().runs.front().text, "日本語の字幕、映像。");
  const auto font = testing::ReadFile(std::string(LUX_UI_CAPTION_FIXTURE_DIR) +
                                      "/noto_sans_jp_subset.ttf");
  ASSERT_TRUE(font.has_value());
  auto rig = CaptionRig(std::move(active), kPresentationOffsetSeconds);
  if (rig == nullptr) {
    return;
  }
  rig->ui->SetCaptionFonts(
      std::make_shared<const std::vector<penumbra::SharedBytes>>(std::vector{
          penumbra::SharedBytes::Adopt({font->begin(), font->end()})}));
  testing::ExpectGolden("caption_ass_japanese", rig->Render());

  constexpr double kFontSwitchSeconds = 2.5;
  auto switched = ActiveAt(*track, kFontSwitchSeconds);
  ASSERT_EQ(switched.size(), 1U);
  const auto& runs = switched.front().runs;
  ASSERT_EQ(runs.size(), 3U);
  EXPECT_EQ(runs[0].font_family, "Inter");
  EXPECT_EQ(runs[1].font_family, "Noto Sans JP");
  EXPECT_EQ(runs[2].font_family, "Inter");
  rig->ui->SetCaptionCues(std::move(switched), static_cast<std::int64_t>(
                                                   kFontSwitchSeconds * 1.0e6));
  testing::ExpectGolden("caption_ass_inline_font_switch", rig->Render());
}

TEST_P(CaptionGoldenTest, AssArabicAndHebrewCaptionsUseRealGlyphs) {
  auto track = NewTrack(TextTrackKind::kSubtitles);
  ASSERT_TRUE(umbra::player::internal::LoadTextTrackPayload(
      *track, Fixture("rtl_scripts.ass"), "", false));
  auto arabic = ActiveAt(*track, kPresentationOffsetSeconds);
  ASSERT_EQ(arabic.size(), 1U);
  ASSERT_EQ(arabic.front().runs.size(), 1U);
  EXPECT_EQ(arabic.front().runs.front().text, "مرحبا بالعالم");
  EXPECT_EQ(arabic.front().runs.front().font_family, "Noto Sans Arabic");
  std::vector<penumbra::SharedBytes> fonts;
  for (const char* name :
       {"/noto_sans_arabic_subset.ttf", "/noto_sans_hebrew_subset.ttf"}) {
    const auto font =
        testing::ReadFile(std::string(LUX_UI_CAPTION_FIXTURE_DIR) + name);
    ASSERT_TRUE(font.has_value());
    fonts.push_back(penumbra::SharedBytes::Adopt({font->begin(), font->end()}));
  }
  auto rig = CaptionRig(std::move(arabic), kPresentationOffsetSeconds);
  if (rig == nullptr) {
    return;
  }
  rig->ui->SetCaptionFonts(
      std::make_shared<const std::vector<penumbra::SharedBytes>>(
          std::move(fonts)));
  testing::ExpectGolden("caption_ass_arabic", rig->Render());

  constexpr double kHebrewSeconds = 2.5;
  auto hebrew = ActiveAt(*track, kHebrewSeconds);
  ASSERT_EQ(hebrew.size(), 1U);
  const auto& runs = hebrew.front().runs;
  ASSERT_EQ(runs.size(), 3U);
  EXPECT_EQ(runs[0].font_family, "Noto Sans Hebrew");
  EXPECT_EQ(runs[1].font_family, "Inter");
  EXPECT_EQ(runs[2].font_family, "Noto Sans Hebrew");
  rig->ui->SetCaptionCues(std::move(hebrew),
                          static_cast<std::int64_t>(kHebrewSeconds * 1.0e6));
  testing::ExpectGolden("caption_ass_hebrew_latin_runs", rig->Render());
}

TEST_P(CaptionGoldenTest, AssViewerTextColourOverridesAuthorColour) {
  auto track = NewTrack(TextTrackKind::kSubtitles);
  ASSERT_TRUE(umbra::player::internal::LoadTextTrackPayload(
      *track, Fixture("placement.ass"), "", false, 0.0));
  auto active = ActiveAt(*track, kPresentationOffsetSeconds);
  ASSERT_EQ(active.size(), 2U);
  ASSERT_FALSE(active.front().runs.empty());
  ASSERT_TRUE(active.front().runs.front().has_foreground_color);
  EXPECT_EQ(active.front().runs.front().foreground_argb, 0xFFFFD060U);
  penumbra::CaptionPreferences preferences;
  preferences.text_color =
      penumbra::CaptionColor{.red = 255, .green = 64, .blue = 255};
  preferences.font_size_scale = 1.5;
  Golden("caption_ass_colour_override", std::move(active),
         kPresentationOffsetSeconds, preferences);
}

TEST_P(CaptionGoldenTest, SsaLegacyAlignmentAndFade) {
  auto track = NewTrack(TextTrackKind::kSubtitles);
  ASSERT_TRUE(umbra::player::internal::LoadTextTrackPayload(
      *track, Fixture("fade.ssa"), "", false, 0.0));
  constexpr double kFadeInSeconds = 1.25;
  constexpr double kOpaqueSeconds = 2.5;
  constexpr double kFadeOutSeconds = 4.0;
  Golden("caption_ssa_fade_in", ActiveAt(*track, kFadeInSeconds),
         kFadeInSeconds);
  Golden("caption_ssa_opaque", ActiveAt(*track, kOpaqueSeconds),
         kOpaqueSeconds);
  Golden("caption_ssa_fade_out", ActiveAt(*track, kFadeOutSeconds),
         kFadeOutSeconds);
}

TEST_P(CaptionGoldenTest, AssUnsupportedTagsRenderStyledFallback) {
  const std::string script = Fixture("degraded.ass");
  const auto parsed = umbra::player::AssParser::Parse(script);
  ASSERT_EQ(parsed.warnings.size(), 2U);
  for (const auto& warning : parsed.warnings) {
    EXPECT_EQ(warning.reason,
              "out-of-subset override tags degraded to styled text");
  }
  auto track = NewTrack(TextTrackKind::kSubtitles);
  ASSERT_TRUE(umbra::player::internal::LoadTextTrackPayload(*track, script, "",
                                                            false, 0.0));
  auto active = ActiveAt(*track, kPresentationOffsetSeconds);
  ASSERT_FALSE(active.empty());
  EXPECT_EQ(active.size(), 1U);
  ASSERT_FALSE(active.front().runs.empty());
  EXPECT_EQ(active.front().runs.size(), 1U);
  const auto& run = active.front().runs.front();
  EXPECT_EQ(run.text, "Styled fallback");
  EXPECT_DOUBLE_EQ(run.font_size, 12.0);
  EXPECT_EQ(run.foreground_argb, 0xFFFFD060U);
  Golden("caption_ass_degraded", std::move(active), kPresentationOffsetSeconds);
}

TEST_P(CaptionGoldenTest, Cea608PopOn) {
  CeaGoldenSequence({
      {.golden = "caption_cea608_blank",
       .visible_text = "",
       .data =
           Cc608(Join({{0x14, 0x20, 0x14, 0x20}, Ascii("POP-ON CAPTION")}))},
      {.golden = "caption_cea608_pop_on",
       .visible_text = "POP-ON CAPTION",
       .data = Cc608({0x14, 0x2F, 0x14, 0x2F})},
      {.golden = "caption_cea608_pop_on",
       .visible_text = "POP-ON CAPTION",
       .data = Cc608(Ascii("SECOND PAGE"))},
      {.golden = "caption_cea608_pop_on_replaced",
       .visible_text = "SECOND PAGE",
       .data = Cc608({0x14, 0x2F, 0x14, 0x2F})},
  });
}

TEST_P(CaptionGoldenTest, Cea608PositionedRows) {
  CeaGoldenSequence({
      {.golden = "caption_cea608_positioned",
       .visible_text = "    THIRD ROW TEXT\nFOURTH ROW, TEXT",
       .data = Cc608(Join({{0x14, 0x20},
                           {0x12, 0x54},
                           Ascii("THIRD ROW TEXT"),
                           {0x12, 0x72},
                           Ascii("FOURTH ROW, TEXT"),
                           {0x14, 0x2F, 0x14, 0x2F}}))},
  });
}

TEST_P(CaptionGoldenTest, Cea608RollUp) {
  CeaGoldenSequence({
      {.golden = "caption_cea608_roll_up",
       .visible_text = "ROLL-UP CAPTION",
       .data =
           Cc608(Join({{0x14, 0x25, 0x14, 0x25}, Ascii("ROLL-UP CAPTION")}))},
      {.golden = "caption_cea608_roll_up_two_rows",
       .visible_text = "ROLL-UP CAPTION\nSECOND LINE",
       .data = Cc608(Join({{0x14, 0x2D}, Ascii("SECOND LINE")}))},
      {.golden = "caption_cea608_roll_up_scrolled",
       .visible_text = "SECOND LINE\nTHIRD LINE",
       .data = Cc608(Join({{0x14, 0x2D}, Ascii("THIRD LINE")}))},
  });
}

TEST_P(CaptionGoldenTest, Cea608PaintOn) {
  CeaGoldenSequence({
      {.golden = "caption_cea608_paint_on_partial",
       .visible_text = "PAINT-ON",
       .data = Cc608(
           Join({{0x14, 0x29, 0x14, 0x29, 0x14, 0x60}, Ascii("PAINT-ON")}))},
      {.golden = "caption_cea608_paint_on",
       .visible_text = "PAINT-ON CAPTION",
       .data = Cc608(Ascii(" CAPTION"))},
      {.golden = "caption_cea608_blank",
       .visible_text = "",
       .data = Cc608({0x14, 0x2C, 0x14, 0x2C})},
  });
}

TEST_P(CaptionGoldenTest, Cea708WindowVisibility) {
  constexpr std::uint8_t kShowWindows = 0x89;
  constexpr std::uint8_t kHideWindows = 0x8A;
  constexpr std::uint8_t kDeleteWindows = 0x8C;
  constexpr std::uint8_t kFirstWindow = 0x01;
  constexpr std::uint8_t kSecondWindow = 0x02;
  CeaGoldenSequence({
      {.golden = "caption_cea708_window",
       .visible_text = "708 WINDOW CAPTION",
       .data = Cc708(0, {{0x98, 0x20, 30, 209, 0x82, 0x11, 0x00},
                         Ascii("708 WINDOW CAPTION")})},
      {.golden = "caption_cea708_window",
       .visible_text = "708 WINDOW CAPTION",
       .data = Cc708(1, {{0x99, 0x00, 59, 20, 0x60, 0x0F, 0x00},
                         Ascii("SECOND WINDOW")})},
      {.golden = "caption_cea708_two_windows",
       .visible_text = "708 WINDOW CAPTIONSECOND WINDOW",
       .data = Cc708(2, {{kShowWindows, kSecondWindow}})},
      {.golden = "caption_cea708_window",
       .visible_text = "708 WINDOW CAPTION",
       .data = Cc708(3, {{kHideWindows, kSecondWindow}})},
      {.golden = "caption_cea708_two_windows",
       .visible_text = "708 WINDOW CAPTIONSECOND WINDOW",
       .data = Cc708(0, {{kShowWindows, kSecondWindow}})},
      {.golden = "caption_cea708_second_window",
       .visible_text = "SECOND WINDOW",
       .data = Cc708(1, {{kDeleteWindows, kFirstWindow}})},
      {.golden = "caption_cea608_blank",
       .visible_text = "",
       .data = Cc708(2, {{kDeleteWindows, kSecondWindow}})},
  });
}

TEST_P(CaptionGoldenTest, CeaFromMpegTs) {
  CeaContainerGoldens(Container::kTs, "caption_cea608_ts", "caption_cea708_ts");
}

TEST_P(CaptionGoldenTest, CeaFromProgressiveMp4) {
  CeaContainerGoldens(Container::kProgressiveMp4, "caption_cea608_mp4",
                      "caption_cea708_mp4");
}

TEST_P(CaptionGoldenTest, CeaFromFragmentedMp4) {
  CeaContainerGoldens(Container::kFragmentedMp4, "caption_cea608_fmp4",
                      "caption_cea708_fmp4");
}

TEST_P(CaptionGoldenTest, RightToLeftCue) {
  TextCue cue = PlainCue("abc");
  cue.right_to_left = true;
  Golden("caption_right_to_left", {std::move(cue)}, kPresentationOffsetSeconds);
}

TEST_P(CaptionGoldenTest, VerticalRightToLeftCue) {
  TextCue cue = PlainCue("Vertical caption\nSecond column");
  cue.vertical = true;
  Golden("caption_vertical_right_to_left", {std::move(cue)},
         kPresentationOffsetSeconds);
}

TEST_P(CaptionGoldenTest, VerticalLeftToRightCue) {
  TextCue cue = PlainCue("Vertical caption\nSecond column");
  cue.vertical = true;
  cue.vertical_growing_right = true;
  Golden("caption_vertical_left_to_right", {std::move(cue)},
         kPresentationOffsetSeconds);
}

TEST_P(CaptionGoldenTest, VerticalJapaneseCueUsesASystemFallbackFont) {
  TextCue cue = PlainCue("日本語の字幕、\n映像。");
  cue.vertical = true;
  auto rig = CaptionRig({cue}, kPresentationOffsetSeconds);
  if (rig == nullptr) {
    return;
  }
  ASSERT_TRUE(
      rig->ui
          ->SetSystemFontProvider(std::make_shared<testing::FakeSystemFonts>(
              std::vector{testing::FixtureSystemFont(
                  std::string(LUX_UI_CAPTION_FIXTURE_DIR) +
                      "/noto_sans_jp_subset.ttf",
                  "NotoSansJP-Regular")}))
          .ok());
  rig->ui->SetCaptionCues(
      {std::move(cue)},
      static_cast<std::int64_t>(kPresentationOffsetSeconds * 1.0e6), {"ja"});
  testing::ExpectGolden("caption_vertical_japanese", rig->Render());
}

TEST_P(CaptionGoldenTest, TextColourPreference) {
  penumbra::CaptionPreferences preferences;
  preferences.text_color =
      penumbra::CaptionColor{.red = 255, .green = 208, .blue = 96};
  StyleGolden("caption_style_text_colour", preferences);
}

TEST_P(CaptionGoldenTest, TextOpacityPreference) {
  penumbra::CaptionPreferences preferences;
  preferences.text_opacity = 0.4;
  StyleGolden("caption_style_text_opacity", preferences);
}

TEST_P(CaptionGoldenTest, BackgroundColourPreference) {
  penumbra::CaptionPreferences preferences;
  preferences.background_color =
      penumbra::CaptionColor{.red = 0, .green = 64, .blue = 160};
  preferences.background_opacity = 1.0;
  StyleGolden("caption_style_background_colour", preferences);
}

TEST_P(CaptionGoldenTest, BackgroundOpacityPreference) {
  penumbra::CaptionPreferences preferences;
  preferences.background_opacity = 0.0;
  StyleGolden("caption_style_background_opacity", preferences);
}

penumbra::CaptionPreferences EdgePreferences(penumbra::CaptionEdgeStyle edge) {
  penumbra::CaptionPreferences preferences;
  preferences.edge_style = edge;
  preferences.font_size_scale = 2.5;
  preferences.text_color =
      penumbra::CaptionColor{.red = 255, .green = 255, .blue = 255};
  preferences.background_opacity = 0.0;
  return preferences;
}

TEST_P(CaptionGoldenTest, UniformEdgePreference) {
  StyleGolden("caption_style_edge_uniform",
              EdgePreferences(penumbra::CaptionEdgeStyle::kUniform));
}

TEST_P(CaptionGoldenTest, DropShadowEdgePreference) {
  StyleGolden("caption_style_edge_drop_shadow",
              EdgePreferences(penumbra::CaptionEdgeStyle::kDropShadow));
}

TEST_P(CaptionGoldenTest, RaisedEdgePreference) {
  StyleGolden("caption_style_edge_raised",
              EdgePreferences(penumbra::CaptionEdgeStyle::kRaised));
}

TEST_P(CaptionGoldenTest, DepressedEdgePreference) {
  StyleGolden("caption_style_edge_depressed",
              EdgePreferences(penumbra::CaptionEdgeStyle::kDepressed));
}

TEST_P(CaptionGoldenTest, WindowColourPreference) {
  penumbra::CaptionPreferences preferences;
  preferences.window_color =
      penumbra::CaptionColor{.red = 160, .green = 32, .blue = 32};
  preferences.window_opacity = 1.0;
  StyleGolden("caption_style_window_colour", preferences);
}

TEST_P(CaptionGoldenTest, WindowOpacityPreference) {
  penumbra::CaptionPreferences preferences;
  preferences.window_opacity = 0.5;
  StyleGolden("caption_style_window_opacity", preferences);
}

TEST_P(CaptionGoldenTest, FontSizeScalePreference) {
  penumbra::CaptionPreferences preferences;
  preferences.font_size_scale = 1.5;
  StyleGolden("caption_style_font_size", preferences);
}

TEST_P(CaptionGoldenTest, PositionOffsetPreference) {
  penumbra::CaptionPreferences preferences;
  preferences.position_offset_percent = -20;
  StyleGolden("caption_style_position_offset", preferences);
}

penumbra::CaptionPreferences ResolvedStylePreferences(
    umbra::settings::TextStyleSource source) {
  umbra::settings::Store store(umbra::settings::GetRegistry(),
                               umbra::settings::Platform::kMacos);
  EXPECT_TRUE(store
                  .Set(umbra::settings::Layer::kUser,
                       umbra::settings::kTextStyleSource, source)
                  .ok());
  EXPECT_TRUE(store
                  .Set(umbra::settings::Layer::kUser,
                       umbra::settings::kTextTextColour, std::string("#40C0FF"))
                  .ok());
  penumbra::CaptionPreferences platform;
  platform.font_size_scale = 1.5;
  platform.text_color =
      penumbra::CaptionColor{.red = 255, .green = 208, .blue = 96};
  return umbra::text::ResolveCaptionPreferences(store.TakeSnapshot(), platform);
}

TEST_P(CaptionGoldenTest, PlatformStyleSourceFillsUnsetPreferences) {
  StyleGolden(
      "caption_style_source_platform",
      ResolvedStylePreferences(umbra::settings::TextStyleSource::kPlatform));
}

TEST_P(CaptionGoldenTest, SettingsStyleSourceIgnoresPlatformPreferences) {
  StyleGolden(
      "caption_style_source_settings",
      ResolvedStylePreferences(umbra::settings::TextStyleSource::kSettings));
}

TEST_P(CaptionGoldenTest, ControlsAvoidanceKeepsCaptionsAboveTheControls) {
  LayoutGolden(
      "caption_layout_avoid_controls",
      CaptionLayoutOptions{.avoid_controls = true, .safe_area_percent = 100});
}

TEST_P(CaptionGoldenTest, AuthoredCaptionsAvoidOnlyTheOpenMenu) {
  testing::RigOptions options;
  options.width = 620;
  auto rig = MakeRig(options);
  if (rig == nullptr) {
    return;
  }
  testing::MenuOpened(rig->harness);
  TextCue left = PlainCue("Left");
  left.id = 1;
  left.line_auto = false;
  left.snap_to_lines = false;
  left.line = 40;
  left.position = 10;
  TextCue right = left;
  right.id = 2;
  right.runs.front().text = "Right";
  right.position = 80;
  rig->ui->SetCaptionCues({left, right}, 0);
  testing::ExpectGolden("caption_layout_menu", rig->Render());
}

TEST_P(CaptionGoldenTest, DisabledControlsAvoidanceLetsCaptionsOverlap) {
  LayoutGolden(
      "caption_layout_controls_overlap",
      CaptionLayoutOptions{.avoid_controls = false, .safe_area_percent = 100});
}

TEST_P(CaptionGoldenTest, SafeAreaInsetsCaptionsFromTheViewportEdges) {
  LayoutGolden(
      "caption_layout_safe_area",
      CaptionLayoutOptions{.avoid_controls = true, .safe_area_percent = 80},
      true);
}

TEST_P(CaptionGoldenTest, DisabledCaptionsPaintNothing) {
  penumbra::CaptionPreferences preferences;
  preferences.enabled = false;
  StyleGolden("caption_style_disabled", preferences);
}

TEST_P(CaptionGoldenTest, OnePixelLayoutShiftFailsWithDiffArtefacts) {
  constexpr double kViewportWidth = testing::kLogicalWidth;
  constexpr double kOnePixelPercent = 100.0 / kViewportWidth;
  const std::string artefact =
      "regression_caption_webvtt_sidecar_" +
      penumbra::desktop::testing::BackendName(GetParam());
  std::filesystem::remove(testing::ActualPath(artefact));
  std::filesystem::remove(testing::DiffPath(artefact));
  auto track = NewTrack(TextTrackKind::kSubtitles);
  ASSERT_TRUE(umbra::player::internal::LoadTextTrackPayload(
      *track, Fixture("sidecar.vtt"), "", false));
  std::vector<TextCue> cues = ActiveAt(*track, kPresentationOffsetSeconds);
  ASSERT_EQ(cues.size(), 1U);
  const double seconds = kPresentationOffsetSeconds;
  std::unique_ptr<Rig> reference = CaptionRig(cues, seconds);
  if (reference == nullptr) {
    return;
  }
  const testing::GoldenComparison same = testing::CompareGolden(
      "caption_webvtt_sidecar", reference->Render(), artefact);
  ASSERT_TRUE(same.loaded);
  EXPECT_TRUE(same.within);
  EXPECT_FALSE(std::filesystem::exists(same.diff_path));

  cues.front().position += kOnePixelPercent;
  std::unique_ptr<Rig> shifted = CaptionRig(cues, seconds);
  ASSERT_NE(shifted, nullptr);
  const testing::GoldenComparison regression = testing::CompareGolden(
      "caption_webvtt_sidecar", shifted->Render(), artefact);
  ASSERT_TRUE(regression.loaded);
  EXPECT_FALSE(regression.within)
      << "exceeding " << regression.result.exceeding_fraction << ", mean "
      << regression.result.mean_difference;
  EXPECT_TRUE(std::filesystem::exists(regression.actual_path));
  EXPECT_TRUE(std::filesystem::exists(regression.diff_path));
  std::filesystem::remove(regression.actual_path);
  std::filesystem::remove(regression.diff_path);
}

INSTANTIATE_TEST_SUITE_P(
    Presenters, CaptionGoldenTest,
    ::testing::ValuesIn(penumbra::desktop::testing::AvailableBackends()),
    [](const ::testing::TestParamInfo<
        penumbra::desktop::testing::PresenterBackend>& info) {
      return penumbra::desktop::testing::BackendName(info.param);
    });

}
}
