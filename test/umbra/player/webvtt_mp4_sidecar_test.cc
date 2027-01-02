#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "caption_conformance_fixture.h"
#include "gtest/gtest.h"
#include "mp4_builder.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/player/text_track.h"
#include "umbra/player/text_track_routing.h"

namespace umbra::player::internal::test {
namespace {

using demux::test::Box;
using demux::test::Bytes;
using demux::test::Concat;
using demux::test::Writer;

constexpr std::string_view kSourceLabel = "urn:lux:test:captions";
constexpr std::string_view kHeader =
    "WEBVTT\n"
    "\n"
    "STYLE\n"
    "::cue(.loud) { color: lime; }\n"
    "\n"
    "REGION\n"
    "id:lower\n"
    "width:40%\n"
    "lines:3\n"
    "regionanchor:0%,100%\n"
    "viewportanchor:10%,90%\n"
    "scroll:up";

struct AuthoredCue {
  std::string_view identifier;
  std::string_view timing;
  std::string_view settings;
  std::string_view payload;
  std::int32_t source_id = 0;
};

constexpr AuthoredCue kStyled{
    .identifier = "styled",
    .timing = "00:01.001 --> 00:02.002",
    .settings = "line:15% position:25% align:start size:60%",
    .payload = "<b>Bold</b> <i>italic</i> <u>under</u>",
    .source_id = 1};
constexpr AuthoredCue kVoiced{
    .identifier = "voiced",
    .timing = "00:02.002 --> 00:03.000",
    .settings = "",
    .payload = "<v Ann><c.loud>Loud</c> &amp; clear</v>\nsecond line",
    .source_id = 2};
constexpr AuthoredCue kRegional{.identifier = "regional",
                                .timing = "00:02.002 --> 00:03.000",
                                .settings = "region:lower align:left",
                                .payload = "<lang fr>Bonjour</lang>",
                                .source_id = 3};
constexpr AuthoredCue kVertical{.identifier = "",
                                .timing = "00:03.000 --> 00:04.000",
                                .settings = "vertical:lr line:-2",
                                .payload = "<ruby>base<rt>note</rt></ruby>",
                                .source_id = 4};
constexpr AuthoredCue kLong{.identifier = "long",
                            .timing = "00:04.000 --> 00:06.000",
                            .settings = "line:10%,center",
                            .payload = "spans two samples",
                            .source_id = 5};
constexpr AuthoredCue kOverlapping{.identifier = "overlapping",
                                   .timing = "00:05.000 --> 00:07.000",
                                   .settings = "position:80%,line-right",
                                   .payload = "starts during the long cue",
                                   .source_id = 6};

std::string Sidecar() {
  std::string document(kHeader);
  document += '\n';
  for (const AuthoredCue& cue :
       {kStyled, kVoiced, kRegional, kVertical, kLong, kOverlapping}) {
    document += "\n";
    if (!cue.identifier.empty()) {
      document += std::string(cue.identifier) + "\n";
    }
    document += std::string(cue.timing) + " " + std::string(cue.settings) +
                "\n" + std::string(cue.payload) + "\n";
  }
  return document;
}

Bytes TextBox(std::string_view type, std::string_view text) {
  Writer writer;
  writer.Text(text);
  return Box(type, writer.Data());
}

Bytes CueBox(const AuthoredCue& cue) {
  Writer source_id;
  source_id.U32(static_cast<std::uint32_t>(cue.source_id));
  std::vector<Bytes> children = {Box("vsid", source_id.Data())};
  if (!cue.identifier.empty()) {
    children.push_back(TextBox("iden", cue.identifier));
  }
  if (!cue.settings.empty()) {
    children.push_back(TextBox("sttg", cue.settings));
  }
  children.push_back(TextBox("payl", cue.payload));
  return Box("vttc", Concat(children));
}

std::vector<WvttSample> Samples() {
  const Bytes empty = Box("vtte", {});
  return {
      {.data = empty, .duration_milliseconds = 1001},
      {.data = CueBox(kStyled), .duration_milliseconds = 1001},
      {.data = Concat({CueBox(kVoiced), CueBox(kRegional)}),
       .duration_milliseconds = 998},
      {.data = CueBox(kVertical), .duration_milliseconds = 1000},
      {.data = CueBox(kLong), .duration_milliseconds = 1000},
      {.data = Concat({CueBox(kLong), CueBox(kOverlapping)}),
       .duration_milliseconds = 1000},
      {.data = CueBox(kOverlapping), .duration_milliseconds = 1000},
      {.data = empty, .duration_milliseconds = 1000},
  };
}

void ExpectSameRun(const StyledTextRun& actual, const StyledTextRun& expected) {
  EXPECT_EQ(actual.text, expected.text);
  EXPECT_EQ(actual.voice, expected.voice);
  EXPECT_EQ(actual.language, expected.language);
  EXPECT_EQ(actual.classes, expected.classes);
  EXPECT_EQ(actual.has_timestamp, expected.has_timestamp);
  EXPECT_DOUBLE_EQ(actual.timestamp, expected.timestamp);
  EXPECT_EQ(actual.bold, expected.bold);
  EXPECT_EQ(actual.italic, expected.italic);
  EXPECT_EQ(actual.underline, expected.underline);
  EXPECT_EQ(actual.font_family, expected.font_family);
  EXPECT_EQ(actual.font_size, expected.font_size);
  EXPECT_EQ(actual.has_foreground_color, expected.has_foreground_color);
  EXPECT_EQ(actual.foreground_argb, expected.foreground_argb);
  EXPECT_EQ(actual.has_background_color, expected.has_background_color);
  EXPECT_EQ(actual.background_argb, expected.background_argb);
  EXPECT_EQ(actual.color, expected.color);
}

void ExpectSamePlacement(const TextCue& actual, const TextCue& expected) {
  EXPECT_EQ(actual.region, expected.region);
  EXPECT_EQ(actual.region_mode, expected.region_mode);
  EXPECT_EQ(actual.line, expected.line);
  EXPECT_EQ(actual.line_auto, expected.line_auto);
  EXPECT_EQ(actual.snap_to_lines, expected.snap_to_lines);
  EXPECT_EQ(actual.line_alignment, expected.line_alignment);
  EXPECT_EQ(actual.position, expected.position);
  EXPECT_EQ(actual.position_alignment, expected.position_alignment);
  EXPECT_EQ(actual.size, expected.size);
  EXPECT_EQ(actual.alignment, expected.alignment);
  EXPECT_EQ(actual.vertical, expected.vertical);
  EXPECT_EQ(actual.vertical_growing_right, expected.vertical_growing_right);
  EXPECT_EQ(actual.right_to_left, expected.right_to_left);
  EXPECT_EQ(actual.ruby_annotation, expected.ruby_annotation);
  EXPECT_EQ(actual.constrain_size_to_anchor, expected.constrain_size_to_anchor);
  EXPECT_EQ(actual.has_region_box, expected.has_region_box);
  EXPECT_EQ(actual.has_region_background, expected.has_region_background);
  EXPECT_EQ(actual.region_background_argb, expected.region_background_argb);
  EXPECT_EQ(actual.line_height, expected.line_height);
  EXPECT_DOUBLE_EQ(actual.region_x_percent, expected.region_x_percent);
  EXPECT_DOUBLE_EQ(actual.region_y_percent, expected.region_y_percent);
  EXPECT_DOUBLE_EQ(actual.region_width_percent, expected.region_width_percent);
  EXPECT_DOUBLE_EQ(actual.region_height_percent,
                   expected.region_height_percent);
}

std::vector<TextCue> SidecarCues() {
  TextTrack track(TextTrackKind::kSubtitles, "", "", std::size_t{1} << 20U);
  EXPECT_TRUE(LoadTextTrackPayload(track, Sidecar(), "", false));
  return track.cues();
}

penumbra::StreamInfo WvttStream(std::string_view header = kHeader,
                                std::string_view source_label = kSourceLabel) {
  std::vector<Bytes> boxes = {TextBox("vttC", header)};
  if (!source_label.empty()) {
    boxes.push_back(TextBox("vlab", source_label));
  }
  penumbra::StreamInfo stream;
  stream.track_id = 1;
  stream.codec_string = "wvtt";
  stream.codec_config = penumbra::SharedBytes::Copy(Concat(boxes));
  return stream;
}

std::shared_ptr<const penumbra::StreamInfo> Description(
    std::string_view header = kHeader,
    std::string_view source_label = kSourceLabel) {
  return std::make_shared<const penumbra::StreamInfo>(
      WvttStream(header, source_label));
}

penumbra::EncodedSample Sample(const Bytes& data, std::int64_t start,
                               std::int64_t end) {
  constexpr penumbra::Rational kMilliseconds = penumbra::Rational::Of(1, 1000);
  penumbra::EncodedSample sample;
  sample.track_id = 1;
  sample.pts = {.value = start, .time_base = kMilliseconds};
  sample.duration = {.value = end - start, .time_base = kMilliseconds};
  sample.data = penumbra::SharedBytes::Copy(data);
  return sample;
}

void Load(TextTrack& track, const Bytes& data, std::int64_t start,
          std::int64_t end) {
  EXPECT_TRUE(
      LoadTextTrackSample(track, WvttStream(), Sample(data, start, end)));
}

void ExpectSpans(const TextTrack& track,
                 const std::vector<std::pair<double, double>>& spans) {
  const std::vector<TextCue> cues = track.cues();
  ASSERT_EQ(cues.size(), spans.size());
  for (std::size_t index = 0; index < cues.size(); ++index) {
    SCOPED_TRACE(index);
    EXPECT_DOUBLE_EQ(cues[index].start_time, spans[index].first);
    EXPECT_DOUBLE_EQ(cues[index].end_time, spans[index].second);
  }
}

TextTrack EmptyTrack() {
  return {TextTrackKind::kSubtitles, "", "", std::size_t{1} << 20U};
}

TEST(WebVttSplitCueTest, JoinsPiecesInAnyOrderAndIgnoresRepeats) {
  TextTrack track = EmptyTrack();
  const Bytes piece = CueBox(kLong);
  Load(track, piece, 6000, 7000);
  Load(track, piece, 4000, 5000);
  ExpectSpans(track, {{4.0, 5.0}, {6.0, 7.0}});
  track.set_mode(TextTrackMode::kHidden);
  track.Update(6.5);
  int changes = 0;
  const auto subscription = track.AddCueChangeListener([&] {
    ++changes;
    ExpectSpans(track, {{4.0, 7.0}});
    EXPECT_EQ(track.ActiveCueCount(), 1U);
  });
  Load(track, piece, 5000, 6000);
  ExpectSpans(track, {{4.0, 7.0}});
  Load(track, piece, 4000, 5000);
  Load(track, piece, 6000, 7000);
  ExpectSpans(track, {{4.0, 7.0}});
  EXPECT_EQ(changes, 1);
}

TEST(WebVttSplitCueTest, KeepsCuesApartWithoutAMatchingSourceId) {
  TextTrack track = EmptyTrack();
  const Bytes anonymous = Box("vttc", TextBox("payl", kLong.payload));
  Load(track, anonymous, 0, 1000);
  Load(track, anonymous, 1000, 2000);
  AuthoredCue other = kLong;
  other.source_id = 9;
  Load(track, CueBox(kLong), 2000, 3000);
  Load(track, CueBox(other), 3000, 4000);
  AuthoredCue changed = kLong;
  changed.payload = "different words";
  Load(track, CueBox(changed), 4000, 5000);
  Load(track, CueBox(kLong), 6000, 7000);
  ExpectSpans(
      track,
      {{0.0, 1.0}, {1.0, 2.0}, {2.0, 3.0}, {3.0, 4.0}, {4.0, 5.0}, {6.0, 7.0}});
}

TEST(WebVttSplitCueTest, ExtendsAnActiveCueWithoutReplacingIt) {
  TextTrack track = EmptyTrack();
  track.set_mode(TextTrackMode::kHidden);
  Load(track, CueBox(kLong), 4000, 5000);
  track.Update(4.5);
  ASSERT_EQ(track.active_cues().size(), 1U);
  const std::uint64_t id = track.active_cues().front().id;
  Load(track, CueBox(kLong), 5000, 6000);
  track.Update(5.5);
  ASSERT_EQ(track.active_cues().size(), 1U);
  EXPECT_EQ(track.active_cues().front().id, id);
}

TEST(WebVttDashSampleTest, AppliesTheHeaderAndJoinsPiecesAcrossSegments) {
  TextTrack track = EmptyTrack();
  const DashTextTiming timing{
      .timeline = {.media_origin = penumbra::MediaTime(),
                   .presentation_origin = penumbra::MediaTime()},
      .period_end = penumbra::MediaTime::Infinite()};
  const Bytes box = Concat({CueBox(kVoiced), CueBox(kRegional)});
  for (const auto& [start, end] :
       {std::pair{std::int64_t{2000}, std::int64_t{3000}},
        std::pair{std::int64_t{3000}, std::int64_t{4000}}}) {
    std::vector<penumbra::EncodedSample> segment = {Sample(box, start, end)};
    segment.front().config_change = Description();
    LoadDashWvttSamples(track, segment, timing);
  }
  ExpectSpans(track, {{2.0, 4.0}, {2.0, 4.0}});
  const std::vector<TextCue> cues = track.cues();
  ASSERT_EQ(cues.size(), 2U);
  EXPECT_TRUE(cues[0].runs.front().has_foreground_color);
  EXPECT_TRUE(cues[1].has_region_box);
}

TEST(WebVttDashSampleTest, KeepsEachSamplesOwnDefinitionsWithinOneBatch) {
  TextTrack track = EmptyTrack();
  const DashTextTiming timing{
      .timeline = {.media_origin = penumbra::MediaTime(),
                   .presentation_origin = penumbra::MediaTime()},
      .period_end = penumbra::MediaTime::Infinite()};
  std::vector<penumbra::EncodedSample> segment = {
      Sample(CueBox(kRegional), 1000, 2000),
      Sample(CueBox(kRegional), 2000, 3000)};
  segment.front().config_change = Description();
  segment.back().config_change = Description("WEBVTT\n");
  LoadDashWvttSamples(track, segment, timing);
  const std::vector<TextCue> cues = track.cues();
  ASSERT_EQ(cues.size(), 2U);
  EXPECT_TRUE(cues[0].has_region_box);
  EXPECT_FALSE(cues[1].has_region_box);
}

TEST(WebVttSampleDescriptionTest, AppliesTheDescriptionCarriedByASample) {
  TextTrack track = EmptyTrack();
  penumbra::EncodedSample sample = Sample(CueBox(kRegional), 1000, 2000);
  sample.config_change = Description();
  ASSERT_TRUE(LoadTextTrackSample(track, WvttStream("WEBVTT\n"), sample));
  ASSERT_EQ(track.cues().size(), 1U);
  EXPECT_TRUE(track.cues().front().has_region_box);
}

TEST(WebVttSampleDescriptionTest, KeepsUsingAChangedProgressiveDescription) {
  AuthoredCue later = kRegional;
  later.payload = "still regional";
  const std::vector<TextCue> cues = DecodeMp4WebVttSamples(
      Container::kProgressiveMp4, "WEBVTT", kSourceLabel,
      {{.data = CueBox(kRegional), .duration_milliseconds = 1000},
       {.data = CueBox(kVoiced),
        .duration_milliseconds = 1000,
        .description = 2},
       {.data = CueBox(later),
        .duration_milliseconds = 1000,
        .description = 2}},
      {demux::test::WvttSampleEntry(kHeader, kSourceLabel)});
  ASSERT_EQ(cues.size(), 3U);
  EXPECT_FALSE(cues[0].has_region_box);
  EXPECT_TRUE(cues[1].runs.front().has_foreground_color);
  EXPECT_TRUE(cues[2].has_region_box);
}

TEST(WebVttSplitCueTest, KeepsTheSameSourceIdFromDifferentLabelsApart) {
  TextTrack track = EmptyTrack();
  const Bytes piece = CueBox(kLong);
  const auto load = [&track, &piece](std::string_view label, std::int64_t start,
                                     std::int64_t end) {
    EXPECT_TRUE(LoadTextTrackSample(track, WvttStream(kHeader, label),
                                    Sample(piece, start, end)));
  };
  load("urn:source:one", 1000, 2000);
  load("urn:source:two", 2000, 3000);
  ExpectSpans(track, {{1.0, 2.0}, {2.0, 3.0}});
  load("urn:source:two", 3000, 4000);
  ExpectSpans(track, {{1.0, 2.0}, {2.0, 4.0}});
}

TEST(WebVttSidecarOrderTest, KeepsAuthoredOrderForCuesThatStartTogether) {
  std::string document = "WEBVTT\n";
  std::vector<std::string> authored;
  for (int index = 0; index < 12; ++index) {
    authored.push_back("cue " + std::to_string(index));
    document += "\n00:01.000 --> 00:02.000\n" + authored.back() + "\n";
  }
  TextTrack track = EmptyTrack();
  ASSERT_TRUE(LoadTextTrackPayload(track, document, "", false));
  std::vector<std::string> loaded;
  for (const TextCue& cue : track.cues()) {
    loaded.push_back(cue.runs.front().text);
  }
  EXPECT_EQ(loaded, authored);
}

class WebVttMp4SidecarTest : public ::testing::TestWithParam<Container> {};

TEST_P(WebVttMp4SidecarTest, YieldsTheSameCuesAsTheSidecar) {
  const std::vector<TextCue> sidecar = SidecarCues();
  const std::vector<TextCue> mp4 =
      DecodeMp4WebVttSamples(GetParam(), kHeader, kSourceLabel, Samples());
  ASSERT_EQ(sidecar.size(), 6U);
  ASSERT_EQ(mp4.size(), sidecar.size());
  ASSERT_EQ(sidecar[1].runs.front().text, "Loud");
  ASSERT_TRUE(sidecar[1].runs.front().has_foreground_color);
  ASSERT_TRUE(sidecar[2].has_region_box);
  for (std::size_t index = 0; index < sidecar.size(); ++index) {
    SCOPED_TRACE(index);
    EXPECT_EQ(mp4[index].id, sidecar[index].id);
    EXPECT_DOUBLE_EQ(mp4[index].start_time, sidecar[index].start_time);
    EXPECT_DOUBLE_EQ(mp4[index].end_time, sidecar[index].end_time);
    ASSERT_EQ(mp4[index].runs.size(), sidecar[index].runs.size());
    for (std::size_t run = 0; run < sidecar[index].runs.size(); ++run) {
      SCOPED_TRACE(run);
      ExpectSameRun(mp4[index].runs[run], sidecar[index].runs[run]);
    }
    ExpectSamePlacement(mp4[index], sidecar[index]);
  }
}

INSTANTIATE_TEST_SUITE_P(Containers, WebVttMp4SidecarTest,
                         ::testing::Values(Container::kProgressiveMp4,
                                           Container::kFragmentedMp4),
                         [](const ::testing::TestParamInfo<Container>& info) {
                           return info.param == Container::kProgressiveMp4
                                      ? "ProgressiveMp4"
                                      : "FragmentedMp4";
                         });

}
}
