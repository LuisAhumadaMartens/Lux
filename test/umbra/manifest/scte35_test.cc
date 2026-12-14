#include "umbra/manifest/scte35.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/escaping.h"
#include "absl/strings/str_cat.h"
#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "umbra/manifest/dash_mpd_parser.h"
#include "umbra/manifest/presentation.h"

namespace umbra::manifest {
namespace {

using ::penumbra::MediaTime;
using ::penumbra::TimeDelta;
using Bytes = std::vector<std::uint8_t>;

std::uint32_t Crc32(const Bytes& data) {
  std::uint32_t crc = 0xFFFFFFFF;
  for (const std::uint8_t byte : data) {
    crc ^= static_cast<std::uint32_t>(byte) << 24;
    for (int bit = 0; bit < 8; ++bit) {
      crc = (crc & 0x80000000) != 0 ? (crc << 1) ^ 0x04C11DB7 : crc << 1;
    }
  }
  return crc;
}

void Append(Bytes& out, std::uint64_t value, int bytes) {
  for (int i = bytes - 1; i >= 0; --i) {
    out.push_back(static_cast<std::uint8_t>(value >> (i * 8)));
  }
}

Bytes BuildSection(std::uint8_t command_type, const Bytes& command,
                   const Bytes& descriptors, std::uint8_t protocol = 0,
                   bool encrypted = false) {
  Bytes body;
  body.push_back(protocol);
  body.push_back(encrypted ? 0x80 : 0x00);
  Append(body, 0, 4);
  body.push_back(0xFF);
  const std::uint32_t tier_and_length =
      (0xFFFU << 12) | static_cast<std::uint32_t>(command.size());
  Append(body, tier_and_length, 3);
  body.push_back(command_type);
  body.insert(body.end(), command.begin(), command.end());
  Append(body, descriptors.size(), 2);
  body.insert(body.end(), descriptors.begin(), descriptors.end());
  Bytes section;
  section.push_back(0xFC);
  const std::size_t length = body.size() + 4;
  section.push_back(static_cast<std::uint8_t>(0x30 | ((length >> 8) & 0x0F)));
  section.push_back(static_cast<std::uint8_t>(length & 0xFF));
  section.insert(section.end(), body.begin(), body.end());
  Append(section, Crc32(section), 4);
  return section;
}

Bytes SpliceInsert(std::uint32_t event_id, bool cancel, bool out,
                   std::optional<std::uint64_t> duration, bool auto_return) {
  Bytes command;
  Append(command, event_id, 4);
  command.push_back(cancel ? 0xFF : 0x7F);
  if (cancel) {
    return command;
  }
  const bool has_duration = duration.has_value();
  command.push_back(static_cast<std::uint8_t>(
      (out ? 0x80 : 0) | 0x40 | (has_duration ? 0x20 : 0) | 0x10 | 0x0F));
  if (has_duration) {
    const std::uint64_t packed =
        (auto_return ? (1ULL << 39) : 0) | (0x3FULL << 33) | *duration;
    Append(command, packed, 5);
  }
  Append(command, 1, 2);
  command.push_back(0);
  command.push_back(0);
  return command;
}

Bytes Segmentation(std::uint32_t event_id, bool cancel, std::uint8_t type_id,
                   std::optional<std::uint64_t> duration) {
  Bytes body;
  Append(body, 0x43554549, 4);
  Append(body, event_id, 4);
  body.push_back(cancel ? 0xFF : 0x7F);
  if (!cancel) {
    body.push_back(static_cast<std::uint8_t>(
        0x80 | (duration.has_value() ? 0x40 : 0) | 0x3F));
    if (duration.has_value()) {
      Append(body, *duration, 5);
    }
    body.push_back(0x0F);
    body.push_back(2);
    body.push_back('a');
    body.push_back('b');
    body.push_back(type_id);
    body.push_back(1);
    body.push_back(1);
  }
  Bytes descriptor;
  descriptor.push_back(0x02);
  descriptor.push_back(static_cast<std::uint8_t>(body.size()));
  descriptor.insert(descriptor.end(), body.begin(), body.end());
  return descriptor;
}

Bytes TimeSignal(const Bytes& descriptors) {
  Bytes command;
  command.push_back(0x80 | 0x7E);
  command.push_back(0);
  command.push_back(0);
  command.push_back(0);
  command.push_back(0);
  return BuildSection(0x06, command, descriptors);
}

std::string Base64(const Bytes& bytes) {
  return absl::Base64Escape(std::string_view(
      reinterpret_cast<const char*>(bytes.data()), bytes.size()));
}

TEST(Scte35ParserTest, ReadsAnOutOfNetworkSpliceInsertWithADuration) {
  const Bytes section =
      BuildSection(0x05, SpliceInsert(42, false, true, 2700000, true), {});
  const auto signals = ParseScte35Section(section);
  ASSERT_TRUE(signals.ok()) << signals.status();
  ASSERT_EQ(signals->size(), 1U);
  EXPECT_EQ((*signals)[0].kind, Scte35SignalKind::kBreakStart);
  EXPECT_EQ((*signals)[0].event_id, 42U);
  EXPECT_EQ((*signals)[0].duration, TimeDelta::FromSeconds(30));
  EXPECT_TRUE((*signals)[0].auto_return);
}

TEST(Scte35ParserTest, ReadsAReturnToNetworkAndACancel) {
  auto signals = ParseScte35Section(BuildSection(
      0x05, SpliceInsert(42, false, false, std::nullopt, false), {}));
  ASSERT_TRUE(signals.ok()) << signals.status();
  ASSERT_EQ(signals->size(), 1U);
  EXPECT_EQ((*signals)[0].kind, Scte35SignalKind::kBreakEnd);
  EXPECT_FALSE((*signals)[0].duration.is_finite());

  signals = ParseScte35Section(BuildSection(
      0x05, SpliceInsert(7, true, false, std::nullopt, false), {}));
  ASSERT_TRUE(signals.ok()) << signals.status();
  ASSERT_EQ(signals->size(), 1U);
  EXPECT_EQ((*signals)[0].kind, Scte35SignalKind::kCancel);
  EXPECT_EQ((*signals)[0].event_id, 7U);
}

TEST(Scte35ParserTest, ReadsSegmentationDescriptorsInATimeSignal) {
  Bytes descriptors = Segmentation(100, false, 0x34, 5400000);
  const Bytes end = Segmentation(101, false, 0x35, std::nullopt);
  descriptors.insert(descriptors.end(), end.begin(), end.end());
  const Bytes ignored = Segmentation(102, false, 0x10, std::nullopt);
  descriptors.insert(descriptors.end(), ignored.begin(), ignored.end());
  const Bytes cancel = Segmentation(103, true, 0, std::nullopt);
  descriptors.insert(descriptors.end(), cancel.begin(), cancel.end());
  const auto signals = ParseScte35Section(TimeSignal(descriptors));
  ASSERT_TRUE(signals.ok()) << signals.status();
  ASSERT_EQ(signals->size(), 3U);
  EXPECT_EQ((*signals)[0].kind, Scte35SignalKind::kBreakStart);
  EXPECT_EQ((*signals)[0].event_id, 100U);
  EXPECT_EQ((*signals)[0].duration, TimeDelta::FromSeconds(60));
  EXPECT_EQ((*signals)[1].kind, Scte35SignalKind::kBreakEnd);
  EXPECT_EQ((*signals)[1].event_id, 101U);
  EXPECT_EQ((*signals)[2].kind, Scte35SignalKind::kCancel);
  EXPECT_EQ((*signals)[2].event_id, 103U);
}

TEST(Scte35ParserTest, ReadsAPublishedTimeSignalSample) {
  const auto signals = ParseScte35Base64(
      "/DA0AAAAAAAA///wBQb+cr0AUAAeAhxDVUVJSAAAjn/"
      "PAAGlmbAICAAAAAAsoKGKNAIAmsnRfg==");
  ASSERT_TRUE(signals.ok()) << signals.status();
  ASSERT_EQ(signals->size(), 1U);
  EXPECT_EQ((*signals)[0].kind, Scte35SignalKind::kBreakStart);
  EXPECT_EQ((*signals)[0].event_id, 0x4800008EU);
  EXPECT_EQ((*signals)[0].duration, TimeDelta::FromSeconds(307));
}

TEST(Scte35ParserTest, IgnoresCommandsThatCarryNoBreak) {
  const auto signals = ParseScte35Section(BuildSection(0x00, {}, {}));
  ASSERT_TRUE(signals.ok()) << signals.status();
  EXPECT_TRUE(signals->empty());
}

TEST(Scte35ParserTest, RejectsMalformedSections) {
  const Bytes good =
      BuildSection(0x05, SpliceInsert(1, false, true, 90000, false), {});
  ASSERT_TRUE(ParseScte35Section(good).ok());

  Bytes bad_crc = good;
  bad_crc.back() ^= 0x01;
  EXPECT_FALSE(ParseScte35Section(bad_crc).ok());

  Bytes bad_table = good;
  bad_table[0] = 0xFB;
  EXPECT_FALSE(ParseScte35Section(bad_table).ok());

  EXPECT_FALSE(ParseScte35Section(Bytes(good.begin(), good.begin() + 10)).ok());
  EXPECT_FALSE(ParseScte35Section(Bytes(good.begin(), good.end() - 1)).ok());
  EXPECT_FALSE(ParseScte35Section({}).ok());

  EXPECT_FALSE(
      ParseScte35Section(
          BuildSection(0x05, SpliceInsert(1, false, true, 90000, false), {}, 1))
          .ok());
  EXPECT_FALSE(
      ParseScte35Section(
          BuildSection(0x05, SpliceInsert(1, false, true, 90000, false), {}, 0,
                       true))
          .ok());
  EXPECT_FALSE(
      ParseScte35Section(BuildSection(0x05, Bytes{0, 0, 0, 1}, {})).ok());
}

TEST(Scte35ParserTest, DecodesBase64WithWhitespaceAndRejectsGarbage) {
  const Bytes section =
      BuildSection(0x05, SpliceInsert(9, false, true, 90000, false), {});
  const std::string encoded = Base64(section);
  const auto signals = ParseScte35Base64(
      absl::StrCat("\n  ", encoded.substr(0, 8), "\n", encoded.substr(8), " "));
  ASSERT_TRUE(signals.ok()) << signals.status();
  EXPECT_EQ(signals->size(), 1U);
  EXPECT_FALSE(ParseScte35Base64("***").ok());
  EXPECT_FALSE(ParseScte35Base64("").ok());
}

TEST(Scte35ParserTest, ConvertsTicksWithoutOverflow) {
  EXPECT_EQ(Scte35TicksToDelta(90000), TimeDelta::FromSeconds(1));
  EXPECT_EQ(Scte35TicksToDelta(0), TimeDelta::FromSeconds(0));
  EXPECT_EQ(Scte35TicksToDelta((1ULL << 40) - 1).InMicroseconds(),
            static_cast<std::int64_t>(((1ULL << 40) - 1) * 1000000 / 90000));
}

Scte35TimedSignal Timed(Scte35SignalKind kind, std::uint32_t id, int seconds,
                        TimeDelta duration = TimeDelta::Unknown(),
                        TimeDelta event_duration = TimeDelta::Unknown()) {
  return Scte35TimedSignal{
      .signal = Scte35Signal{.kind = kind,
                             .event_id = id,
                             .duration = duration,
                             .auto_return = false},
      .time = MediaTime::FromMicroseconds(seconds * 1000000LL),
      .event_duration = event_duration};
}

TEST(Scte35BreaksTest, StartsUseTheSignalOrTheEventDuration) {
  const std::vector<Scte35TimedSignal> signals = {
      Timed(Scte35SignalKind::kBreakStart, 1, 10, TimeDelta::FromSeconds(30)),
      Timed(Scte35SignalKind::kBreakStart, 2, 100, TimeDelta::FromSeconds(30),
            TimeDelta::FromSeconds(20))};
  const auto breaks = AdBreaksFromScte35(signals);
  ASSERT_EQ(breaks.size(), 2U);
  EXPECT_EQ(breaks[0].id, "scte35-1");
  EXPECT_EQ(breaks[0].start, MediaTime::FromMicroseconds(10000000));
  EXPECT_EQ(breaks[0].duration, TimeDelta::FromSeconds(30));
  EXPECT_EQ(breaks[1].duration, TimeDelta::FromSeconds(20));
}

TEST(Scte35BreaksTest, AnEndClosesTheMatchingOrLatestOpenBreak) {
  const std::vector<Scte35TimedSignal> signals = {
      Timed(Scte35SignalKind::kBreakStart, 1, 10),
      Timed(Scte35SignalKind::kBreakStart, 2, 20),
      Timed(Scte35SignalKind::kBreakEnd, 1, 50),
      Timed(Scte35SignalKind::kBreakEnd, 9, 60)};
  const auto breaks = AdBreaksFromScte35(signals);
  ASSERT_EQ(breaks.size(), 2U);
  EXPECT_EQ(breaks[0].duration, TimeDelta::FromSeconds(40));
  EXPECT_EQ(breaks[1].duration, TimeDelta::FromSeconds(40));
}

TEST(Scte35BreaksTest, AnEndWithoutAStartIsIgnored) {
  const std::vector<Scte35TimedSignal> signals = {
      Timed(Scte35SignalKind::kBreakEnd, 1, 5),
      Timed(Scte35SignalKind::kBreakStart, 2, 10, TimeDelta::FromSeconds(5)),
      Timed(Scte35SignalKind::kBreakEnd, 3, 12)};
  const auto breaks = AdBreaksFromScte35(signals);
  ASSERT_EQ(breaks.size(), 1U);
  EXPECT_EQ(breaks[0].duration, TimeDelta::FromSeconds(5));
}

TEST(Scte35BreaksTest, RepeatedStartsCollapseAndCancelsRemove) {
  const std::vector<Scte35TimedSignal> signals = {
      Timed(Scte35SignalKind::kBreakStart, 1, 10, TimeDelta::FromSeconds(30)),
      Timed(Scte35SignalKind::kBreakStart, 1, 10, TimeDelta::FromSeconds(30)),
      Timed(Scte35SignalKind::kBreakStart, 2, 100, TimeDelta::FromSeconds(30)),
      Timed(Scte35SignalKind::kCancel, 1, 11),
      Timed(Scte35SignalKind::kCancel, 77, 11)};
  const auto breaks = AdBreaksFromScte35(signals);
  ASSERT_EQ(breaks.size(), 1U);
  EXPECT_EQ(breaks[0].id, "scte35-2");
}

TEST(Scte35BreaksTest, CancellingAnOpenBreakKeepsLaterEndsPaired) {
  const std::vector<Scte35TimedSignal> signals = {
      Timed(Scte35SignalKind::kBreakStart, 1, 10),
      Timed(Scte35SignalKind::kBreakStart, 2, 20),
      Timed(Scte35SignalKind::kCancel, 1, 21),
      Timed(Scte35SignalKind::kBreakEnd, 2, 40)};
  const auto breaks = AdBreaksFromScte35(signals);
  ASSERT_EQ(breaks.size(), 1U);
  EXPECT_EQ(breaks[0].id, "scte35-2");
  EXPECT_EQ(breaks[0].duration, TimeDelta::FromSeconds(20));
}

TEST(Scte35BreaksTest, SignalsAreOrderedByTime) {
  const std::vector<Scte35TimedSignal> signals = {
      Timed(Scte35SignalKind::kBreakEnd, 1, 40),
      Timed(Scte35SignalKind::kBreakStart, 1, 10)};
  const auto breaks = AdBreaksFromScte35(signals);
  ASSERT_EQ(breaks.size(), 1U);
  EXPECT_EQ(breaks[0].duration, TimeDelta::FromSeconds(30));
}

TEST(Scte35BreaksTest, UnknownTimesAreSkipped) {
  Scte35TimedSignal unknown =
      Timed(Scte35SignalKind::kBreakStart, 1, 10, TimeDelta::FromSeconds(1));
  unknown.time = MediaTime::Unknown();
  EXPECT_TRUE(
      AdBreaksFromScte35(std::vector<Scte35TimedSignal>{unknown}).empty());
}

TEST(Scte35EmsgTest, ParsesTheBinaryScheme) {
  const Bytes message =
      BuildSection(0x05, SpliceInsert(5, false, true, 450000, true), {});
  const auto signals = Scte35SignalsFromEmsg(
      kScte35BinaryScheme, message, MediaTime::FromMicroseconds(12000000),
      TimeDelta::Unknown());
  ASSERT_TRUE(signals.ok()) << signals.status();
  ASSERT_EQ(signals->size(), 1U);
  const auto breaks = AdBreaksFromScte35(*signals);
  ASSERT_EQ(breaks.size(), 1U);
  EXPECT_EQ(breaks[0].id, "scte35-5");
  EXPECT_EQ(breaks[0].start, MediaTime::FromMicroseconds(12000000));
  EXPECT_EQ(breaks[0].duration, TimeDelta::FromSeconds(5));
}

TEST(Scte35EmsgTest, OtherSchemesYieldNothingAndBadPayloadsFail) {
  const Bytes message =
      BuildSection(0x05, SpliceInsert(5, false, true, 450000, true), {});
  const auto other = Scte35SignalsFromEmsg("urn:mpeg:dash:event:2012", message,
                                           MediaTime::FromMicroseconds(0),
                                           TimeDelta::Unknown());
  ASSERT_TRUE(other.ok());
  EXPECT_TRUE(other->empty());
  EXPECT_FALSE(Scte35SignalsFromEmsg(kScte35BinaryScheme, Bytes{1, 2, 3},
                                     MediaTime::FromMicroseconds(0),
                                     TimeDelta::Unknown())
                   .ok());
}

std::string Mpd(std::string_view event_stream) {
  return absl::StrCat(
      "<MPD type='dynamic' xmlns:scte35='http://www.scte.org/schemas/35'>"
      "<Period id='p' start='PT0S'>",
      event_stream,
      "<AdaptationSet id='a' mimeType='video/mp4'><Representation id='r' "
      "bandwidth='100'><SegmentBase/></Representation></AdaptationSet>"
      "</Period></MPD>");
}

TEST(DashScte35Test, ReadsBinaryEventsFromTheXmlPlusBinaryScheme) {
  const std::string start = Base64(
      BuildSection(0x05, SpliceInsert(11, false, true, 2700000, true), {}));
  const std::string xml = Mpd(absl::StrCat(
      "<EventStream schemeIdUri='urn:scte:scte35:2014:xml+bin' "
      "timescale='1000'>"
      "<Event presentationTime='20000' id='x'><scte35:Signal><scte35:Binary>",
      start, "</scte35:Binary></scte35:Signal></Event></EventStream>"));
  const auto parsed = ParseDashMpd(xml);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->ad_breaks.size(), 1U);
  EXPECT_EQ(parsed->ad_breaks[0].id, "scte35-11");
  EXPECT_EQ(parsed->ad_breaks[0].start, MediaTime::FromMicroseconds(20000000));
  EXPECT_EQ(parsed->ad_breaks[0].duration, TimeDelta::FromSeconds(30));
}

TEST(DashScte35Test, PairsStartAndEndEventsAcrossAStream) {
  const std::string start =
      Base64(TimeSignal(Segmentation(5, false, 0x34, std::nullopt)));
  const std::string end =
      Base64(TimeSignal(Segmentation(6, false, 0x35, std::nullopt)));
  const std::string xml = Mpd(absl::StrCat(
      "<EventStream schemeIdUri='urn:scte:scte35:2014:xml+bin' timescale='1'>"
      "<Event presentationTime='5'><Signal><Binary>",
      start,
      "</Binary></Signal></Event><Event presentationTime='65'><Signal><Binary>",
      end, "</Binary></Signal></Event></EventStream>"));
  const auto parsed = ParseDashMpd(xml);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->ad_breaks.size(), 1U);
  EXPECT_EQ(parsed->ad_breaks[0].start, MediaTime::FromMicroseconds(5000000));
  EXPECT_EQ(parsed->ad_breaks[0].duration, TimeDelta::FromSeconds(60));
}

TEST(DashScte35Test, ReadsTheXmlSchemeAndPrefersTheEventDuration) {
  const std::string xml = Mpd(
      "<EventStream schemeIdUri='urn:scte:scte35:2013:xml' timescale='90000'>"
      "<Event presentationTime='900000' duration='1800000'>"
      "<scte35:SpliceInfoSection ptsAdjustment='0' tier='4095'>"
      "<scte35:SpliceInsert spliceEventId='77' outOfNetworkIndicator='true' "
      "uniqueProgramId='1' availNum='1' availsExpected='1'>"
      "<scte35:BreakDuration autoReturn='true' duration='2700000'/>"
      "</scte35:SpliceInsert></scte35:SpliceInfoSection></Event>"
      "<Event presentationTime='9000000'>"
      "<scte35:SpliceInfoSection>"
      "<scte35:SegmentationDescriptor segmentationEventId='80' "
      "segmentationTypeId='52' segmentationDuration='450000'/>"
      "</scte35:SpliceInfoSection></Event></EventStream>");
  const auto parsed = ParseDashMpd(xml);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->ad_breaks.size(), 2U);
  EXPECT_EQ(parsed->ad_breaks[0].id, "scte35-77");
  EXPECT_EQ(parsed->ad_breaks[0].start, MediaTime::FromMicroseconds(10000000));
  EXPECT_EQ(parsed->ad_breaks[0].duration, TimeDelta::FromSeconds(20));
  EXPECT_EQ(parsed->ad_breaks[1].id, "scte35-80");
  EXPECT_EQ(parsed->ad_breaks[1].start, MediaTime::FromMicroseconds(100000000));
  EXPECT_EQ(parsed->ad_breaks[1].duration, TimeDelta::FromSeconds(5));
}

TEST(DashScte35Test, ReadsASpliceInfoSectionWrappedInASignal) {
  const std::string xml =
      Mpd("<EventStream schemeIdUri='urn:scte:scte35:2013:xml' timescale='1'>"
          "<Event presentationTime='12' duration='8'>"
          "<Signal xmlns='http://www.scte.org/schemas/35'>"
          "<SpliceInfoSection><SpliceInsert spliceEventId='21' "
          "outOfNetworkIndicator='true'/></SpliceInfoSection></Signal></Event>"
          "<Event presentationTime='40'><Signal><Binary>AAAA</Binary></Signal>"
          "</Event></EventStream>");
  const auto parsed = ParseDashMpd(xml);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->ad_breaks.size(), 1U);
  EXPECT_EQ(parsed->ad_breaks[0].id, "scte35-21");
  EXPECT_EQ(parsed->ad_breaks[0].start, MediaTime::FromMicroseconds(12000000));
  EXPECT_EQ(parsed->ad_breaks[0].duration, TimeDelta::FromSeconds(8));
}

TEST(DashScte35Test, ReadsPlainBase64FromTheBinaryScheme) {
  const std::string payload = Base64(
      BuildSection(0x05, SpliceInsert(3, false, true, 90000, false), {}));
  const std::string xml = Mpd(absl::StrCat(
      "<EventStream schemeIdUri='urn:scte:scte35:2013:bin' timescale='1'>"
      "<Event presentationTime='4'>",
      payload, "</Event></EventStream>"));
  const auto parsed = ParseDashMpd(xml);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->ad_breaks.size(), 1U);
  EXPECT_EQ(parsed->ad_breaks[0].id, "scte35-3");
}

TEST(DashScte35Test, SkipsMalformedPayloadsWithoutFailingTheManifest) {
  const std::string xml = Mpd(
      "<EventStream schemeIdUri='urn:scte:scte35:2014:xml+bin' timescale='1'>"
      "<Event "
      "presentationTime='1'><Signal><Binary>AAAA</Binary></Signal></Event>"
      "<Event presentationTime='2'><Signal/></Event>"
      "<Event presentationTime='3'>not base64!</Event></EventStream>"
      "<EventStream schemeIdUri='urn:scte:scte35:2013:xml' timescale='1'>"
      "<Event presentationTime='4'><SpliceInfoSection>"
      "<SpliceInsert outOfNetworkIndicator='true'/></SpliceInfoSection></Event>"
      "<Event presentationTime='5'/></EventStream>");
  const auto parsed = ParseDashMpd(xml);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  EXPECT_TRUE(parsed->ad_breaks.empty());
}

TEST(DashScte35Test, OtherSchemesKeepBecomingPlainBreaks) {
  const std::string xml =
      Mpd("<EventStream schemeIdUri='urn:example:ad' timescale='1'>"
          "<Event id='e' presentationTime='9' duration='3'/></EventStream>");
  const auto parsed = ParseDashMpd(xml);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  ASSERT_EQ(parsed->ad_breaks.size(), 1U);
  EXPECT_EQ(parsed->ad_breaks[0].id, "e");
  EXPECT_EQ(parsed->ad_breaks[0].duration, TimeDelta::FromSeconds(3));
}

}
}
