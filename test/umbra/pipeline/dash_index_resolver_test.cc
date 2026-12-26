#include "umbra/pipeline/dash_index_resolver.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "gtest/gtest.h"
#include "mkv_builder.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/shared_bytes.h"
#include "umbra/demux/ebml.h"
#include "umbra/manifest/segment.h"
#include "umbra/manifest/segment_index.h"

namespace umbra::pipeline {
namespace {

using manifest::ByteRange;
using manifest::IndexLocation;

void U32(std::vector<std::uint8_t>& out, std::uint32_t value) {
  for (int shift = 24; shift >= 0; shift -= 8) {
    out.push_back(static_cast<std::uint8_t>(value >> shift));
  }
}

void U64(std::vector<std::uint8_t>& out, std::uint64_t value) {
  U32(out, static_cast<std::uint32_t>(value >> 32));
  U32(out, static_cast<std::uint32_t>(value));
}

std::vector<std::uint8_t> Sidx(std::uint32_t timescale = 3,
                               std::uint64_t earliest = 1,
                               std::uint64_t offset = 5,
                               std::uint32_t first_size = 100,
                               std::uint32_t duration = 1,
                               bool version1 = false) {
  std::vector<std::uint8_t> out;
  U32(out, version1 ? 64 : 56);
  U32(out, 0x73696478);
  U32(out, version1 ? 0x01000000 : 0);
  U32(out, 1);
  U32(out, timescale);
  if (version1) {
    U64(out, earliest);
    U64(out, offset);
  } else {
    U32(out, static_cast<std::uint32_t>(earliest));
    U32(out, static_cast<std::uint32_t>(offset));
  }
  U32(out, 2);
  U32(out, first_size);
  U32(out, duration);
  U32(out, 0);
  U32(out, 200);
  U32(out, duration);
  U32(out, 0);
  return out;
}

IndexLocation Location(std::int64_t offset, std::int64_t size, bool exact) {
  return {.source = IndexLocation::Source::kDashSegmentIndexBox,
          .uri = "video.mp4",
          .byte_range = ByteRange{.offset = offset, .length = size},
          .init_section = std::nullopt,
          .index_range_exact = exact,
          .period_start = penumbra::MediaTime::Zero(),
          .presentation_time_offset = 0,
          .timescale = 1};
}

TEST(DashIndexResolverTest, ResolvesExactRangesAndCarriesInitialization) {
  auto bytes = Sidx();
  auto location = Location(1000, static_cast<std::int64_t>(bytes.size()), true);
  location.init_section =
      manifest::InitSection{.uri = "init.mp4",
                            .byte_range = ByteRange{.offset = 0, .length = 100},
                            .key_index = std::nullopt};
  auto result = CreateDashIndexResolver()->ParseIndex(
      location, "https://example.test/video.mp4",
      penumbra::SharedBytes::Copy(bytes), penumbra::SharedBytes());
  ASSERT_TRUE(result.ok()) << result.status();
  const auto& index = **result;
  ASSERT_EQ(index.size(), 2);
  EXPECT_EQ(index.FirstSequenceNumber(), 1);
  EXPECT_EQ(index.At(0).uri, "https://example.test/video.mp4");
  EXPECT_EQ(index.At(0).byte_range, (ByteRange{.offset = 1061, .length = 100}));
  EXPECT_EQ(index.At(1).byte_range, (ByteRange{.offset = 1161, .length = 200}));
  EXPECT_EQ(index.At(0).start.InMicroseconds(), 333333);
  EXPECT_EQ(index.At(0).duration.InMicroseconds(), 333333);
  EXPECT_EQ(index.At(1).start.InMicroseconds(), 666666);
  EXPECT_EQ(index.At(1).duration.InMicroseconds(), 333334);
  EXPECT_EQ(index.At(0).init_index, 0);
  ASSERT_EQ(index.InitSections().size(), 1);
  EXPECT_EQ(index.InitSections()[0], *location.init_section);
  EXPECT_EQ(index.FindByTime(index.At(1).start), 1);
  EXPECT_EQ(index.FindBySequence(2), 1);
}

TEST(DashIndexResolverTest, ScansNonExactBoxRangeAndUsesActualBoxEnd) {
  std::vector<std::uint8_t> bytes;
  U32(bytes, 8);
  U32(bytes, 0x66726565);
  auto sidx = Sidx(1000, 9000, 7, 100, 1000, true);
  bytes.insert(bytes.end(), sidx.begin(), sidx.end());
  U32(bytes, 8);
  U32(bytes, 0x66726565);
  auto resolver = CreateDashIndexResolver();
  auto location = Location(100, static_cast<std::int64_t>(bytes.size()), false);
  auto result = resolver->ParseIndex(location, "video",
                                     penumbra::SharedBytes::Copy(bytes),
                                     penumbra::SharedBytes());
  ASSERT_TRUE(result.ok()) << result.status();
  EXPECT_EQ((**result).At(0).byte_range,
            (ByteRange{.offset = 179, .length = 100}));
  EXPECT_EQ((**result).At(0).start.InMicroseconds(), 9000000);
  EXPECT_FALSE((**result).At(0).init_index.has_value());
  location.index_range_exact = true;
  EXPECT_FALSE(resolver
                   ->ParseIndex(location, "video",
                                penumbra::SharedBytes::Copy(bytes),
                                penumbra::SharedBytes())
                   .ok());
}

TEST(DashIndexResolverTest, InfersInitializationFromCompleteResourcePrefix) {
  std::vector<std::uint8_t> bytes;
  U32(bytes, 8);
  U32(bytes, 0x66747970);
  U32(bytes, 8);
  U32(bytes, 0x6d6f6f76);
  const auto sidx = Sidx();
  bytes.insert(bytes.end(), sidx.begin(), sidx.end());
  auto resolver = CreateDashIndexResolver();
  auto location = Location(0, static_cast<std::int64_t>(bytes.size()), false);
  auto result = resolver->ParseIndex(location, "https://example.test/video.mp4",
                                     penumbra::SharedBytes::Copy(bytes),
                                     penumbra::SharedBytes());
  ASSERT_TRUE(result.ok()) << result.status();
  ASSERT_EQ((**result).InitSections().size(), 1U);
  EXPECT_EQ((**result).InitSections()[0].uri, "https://example.test/video.mp4");
  EXPECT_EQ((**result).InitSections()[0].byte_range,
            (ByteRange{.offset = 0, .length = 16}));
  EXPECT_EQ((**result).At(0).init_index, 0);
  EXPECT_EQ((**result).At(1).init_index, 0);
  EXPECT_EQ((**result).At(0).byte_range,
            (ByteRange{.offset = 77, .length = 100}));

  location.source = IndexLocation::Source::kDashSegmentBase;
  location.byte_range.reset();
  result = resolver->ParseIndex(location, "https://example.test/video.mp4",
                                penumbra::SharedBytes::Copy(bytes),
                                penumbra::SharedBytes());
  ASSERT_TRUE(result.ok()) << result.status();
  ASSERT_EQ((**result).InitSections().size(), 1U);
  EXPECT_EQ((**result).InitSections()[0].byte_range,
            (ByteRange{.offset = 0, .length = 16}));

  location.init_section = manifest::InitSection{.uri = "explicit.mp4",
                                                .byte_range = std::nullopt,
                                                .key_index = std::nullopt};
  result = resolver->ParseIndex(location, "https://example.test/video.mp4",
                                penumbra::SharedBytes::Copy(bytes),
                                penumbra::SharedBytes());
  ASSERT_TRUE(result.ok()) << result.status();
  ASSERT_EQ((**result).InitSections().size(), 1U);
  EXPECT_EQ((**result).InitSections()[0], *location.init_section);
}

TEST(DashIndexResolverTest, DoesNotInferAmbiguousInitialization) {
  auto resolver = CreateDashIndexResolver();
  for (const auto& types :
       {std::vector<std::uint32_t>{0x66747970},
        std::vector<std::uint32_t>{0x6d6f6f76, 0x66747970},
        std::vector<std::uint32_t>{0x66747970, 0x66726565, 0x6d6f6f76}}) {
    std::vector<std::uint8_t> bytes;
    for (const auto type : types) {
      U32(bytes, 8);
      U32(bytes, type);
    }
    const auto sidx = Sidx();
    bytes.insert(bytes.end(), sidx.begin(), sidx.end());
    const auto location =
        Location(0, static_cast<std::int64_t>(bytes.size()), false);
    const auto result = resolver->ParseIndex(location, "video",
                                             penumbra::SharedBytes::Copy(bytes),
                                             penumbra::SharedBytes());
    ASSERT_TRUE(result.ok()) << result.status();
    EXPECT_TRUE((**result).InitSections().empty());
  }
  std::vector<std::uint8_t> bytes;
  U32(bytes, 8);
  U32(bytes, 0x66747970);
  U32(bytes, 8);
  U32(bytes, 0x6d6f6f76);
  const auto sidx = Sidx();
  bytes.insert(bytes.end(), sidx.begin(), sidx.end());
  const auto result = resolver->ParseIndex(
      Location(100, static_cast<std::int64_t>(bytes.size()), false), "video",
      penumbra::SharedBytes::Copy(bytes), penumbra::SharedBytes());
  ASSERT_TRUE(result.ok()) << result.status();
  EXPECT_TRUE((**result).InitSections().empty());
}

TEST(DashIndexResolverTest, MapsPeriodAndOffsetAcrossDifferentTimescales) {
  auto bytes = Sidx(3, 1, 0, 100, 1);
  auto location = Location(0, static_cast<std::int64_t>(bytes.size()), true);
  location.period_start = penumbra::MediaTime::FromSeconds(10);
  location.presentation_time_offset = 1;
  location.timescale = 2;
  auto result = CreateDashIndexResolver()->ParseIndex(
      location, "video", penumbra::SharedBytes::Copy(bytes),
      penumbra::SharedBytes());
  ASSERT_TRUE(result.ok()) << result.status();
  EXPECT_EQ((**result).At(0).start.InMicroseconds(), 9833333);
  EXPECT_EQ((**result).At(0).duration.InMicroseconds(), 333333);
  EXPECT_EQ((**result).At(1).start.InMicroseconds(), 10166666);
  location.period_start = penumbra::MediaTime::Infinite();
  EXPECT_FALSE(CreateDashIndexResolver()
                   ->ParseIndex(location, "video",
                                penumbra::SharedBytes::Copy(bytes),
                                penumbra::SharedBytes())
                   .ok());
}

TEST(DashIndexResolverTest, HandlesLargeTimescaleAndFractionalOffsetRounding) {
  auto bytes = Sidx(4000000000U, 4000000000ULL, 0, 100, 4000000, true);
  auto location = Location(0, static_cast<std::int64_t>(bytes.size()), true);
  location.presentation_time_offset = 1;
  location.timescale = 3;
  auto result = CreateDashIndexResolver()->ParseIndex(
      location, "video", penumbra::SharedBytes::Copy(bytes),
      penumbra::SharedBytes());
  ASSERT_TRUE(result.ok()) << result.status();
  EXPECT_EQ((**result).At(0).start.InMicroseconds(), 666666);
  EXPECT_EQ((**result).At(0).duration.InMicroseconds(), 1000);
}

TEST(DashIndexResolverTest, HandlesExtendedBoxHeaderWithoutRange) {
  const auto ordinary = Sidx();
  std::vector<std::uint8_t> bytes;
  U32(bytes, 1);
  U32(bytes, 0x73696478);
  U64(bytes, ordinary.size() + 8);
  bytes.insert(bytes.end(), ordinary.begin() + 8, ordinary.end());
  IndexLocation location;
  location.source = IndexLocation::Source::kDashSegmentBase;
  auto result = CreateDashIndexResolver()->ParseIndex(
      location, "video", penumbra::SharedBytes::Copy(bytes),
      penumbra::SharedBytes());
  ASSERT_TRUE(result.ok()) << result.status();
  EXPECT_EQ((**result).At(0).byte_range,
            (ByteRange{.offset = 69, .length = 100}));
}

TEST(DashIndexResolverTest, RejectsMalformedInputAndUnsupportedReferences) {
  auto resolver = CreateDashIndexResolver();
  auto check = [&](std::vector<std::uint8_t> bytes) {
    return resolver->ParseIndex(
        Location(0, static_cast<std::int64_t>(bytes.size()), true), "video",
        penumbra::SharedBytes::Copy(bytes), penumbra::SharedBytes());
  };
  EXPECT_FALSE(check(Sidx(0)).ok());
  EXPECT_FALSE(check(Sidx(3, 1, 0, 0)).ok());
  EXPECT_FALSE(check(Sidx(3, 1, 0, 100, 0)).ok());
  EXPECT_FALSE(check(Sidx(3, 1, 0, 0x80000064)).ok());
  EXPECT_FALSE(
      check(Sidx(3, 1, std::numeric_limits<std::uint64_t>::max(), 100, 1, true))
          .ok());
  EXPECT_FALSE(
      check(Sidx(1, std::numeric_limits<std::uint64_t>::max(), 0, 100, 1, true))
          .ok());
  EXPECT_FALSE(
      check(Sidx(0xffffffff, std::numeric_limits<std::uint64_t>::max() - 1, 0,
                 100, 2, true))
          .ok());
  EXPECT_FALSE(check(Sidx(0xffffffff, 0, 0, 100, 1)).ok());
  auto truncated = Sidx();
  truncated.pop_back();
  EXPECT_FALSE(check(truncated).ok());
  auto unsupported = Sidx();
  unsupported[8] = 2;
  EXPECT_EQ(check(unsupported).status().code(),
            absl::StatusCode::kUnimplemented);
  auto hls = Location(0, 56, true);
  hls.source = IndexLocation::Source::kHlsMediaPlaylist;
  EXPECT_EQ(resolver
                ->ParseIndex(hls, "video", penumbra::SharedBytes::Copy(Sidx()),
                             penumbra::SharedBytes())
                .status()
                .code(),
            absl::StatusCode::kUnimplemented);
}

TEST(DashIndexResolverTest, RejectsAmbiguousAndMissingBoxes) {
  auto resolver = CreateDashIndexResolver();
  auto first = Sidx();
  auto second = Sidx();
  first.insert(first.end(), second.begin(), second.end());
  auto location = Location(0, static_cast<std::int64_t>(first.size()), false);
  EXPECT_EQ(
      resolver
          ->ParseIndex(location, "video", penumbra::SharedBytes::Copy(first),
                       penumbra::SharedBytes())
          .status()
          .code(),
      absl::StatusCode::kUnimplemented);
  std::vector<std::uint8_t> free_box;
  U32(free_box, 8);
  U32(free_box, 0x66726565);
  location = Location(0, 8, false);
  EXPECT_FALSE(resolver
                   ->ParseIndex(location, "video",
                                penumbra::SharedBytes::Copy(free_box),
                                penumbra::SharedBytes())
                   .ok());
  location.byte_range.reset();
  EXPECT_FALSE(resolver
                   ->ParseIndex(location, "video",
                                penumbra::SharedBytes::Copy(first),
                                penumbra::SharedBytes())
                   .ok());
}

TEST(DashIndexResolverTest, RejectsWebmIndexesWithoutAnInitializationRange) {
  for (const std::vector<std::uint8_t>& bytes :
       {std::vector<std::uint8_t>{0x1C, 0x53, 0xBB, 0x6B, 0x80},
        std::vector<std::uint8_t>{0x1A, 0x45, 0xDF, 0xA3, 0x80}}) {
    const auto location =
        Location(0, static_cast<std::int64_t>(bytes.size()), false);
    const auto result = CreateDashIndexResolver()->ParseIndex(
        location, "video.webm", penumbra::SharedBytes::Copy(bytes),
        penumbra::SharedBytes());
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), absl::StatusCode::kUnimplemented);
  }
}

TEST(DashIndexResolverTest, RejectsBadRangesAndInitialization) {
  auto resolver = CreateDashIndexResolver();
  auto bytes = penumbra::SharedBytes::Copy(Sidx());
  for (auto range :
       {ByteRange{.offset = -1, .length = 56},
        ByteRange{.offset = 0, .length = 55},
        ByteRange{.offset = std::numeric_limits<std::int64_t>::max() - 10,
                  .length = 56}}) {
    auto location = Location(range.offset, range.length, true);
    EXPECT_FALSE(
        resolver->ParseIndex(location, "video", bytes, penumbra::SharedBytes())
            .ok());
  }
  auto location = Location(0, 56, true);
  location.init_section = manifest::InitSection{
      .uri = "", .byte_range = std::nullopt, .key_index = std::nullopt};
  EXPECT_FALSE(
      resolver->ParseIndex(location, "video", bytes, penumbra::SharedBytes())
          .ok());
  location.init_section =
      manifest::InitSection{.uri = "init",
                            .byte_range = ByteRange{.offset = 0, .length = 0},
                            .key_index = std::nullopt};
  EXPECT_FALSE(
      resolver->ParseIndex(location, "video", bytes, penumbra::SharedBytes())
          .ok());
  location.init_section = manifest::InitSection{
      .uri = "init", .byte_range = std::nullopt, .key_index = 0};
  EXPECT_FALSE(
      resolver->ParseIndex(location, "video", bytes, penumbra::SharedBytes())
          .ok());
  location.init_section.reset();
  location.byte_range = ByteRange{
      .offset = std::numeric_limits<std::int64_t>::max() - 56, .length = 56};
  EXPECT_FALSE(
      resolver->ParseIndex(location, "video", bytes, penumbra::SharedBytes())
          .ok());
  location = Location(0, 56, true);
  location.period_start = penumbra::MediaTime::FromMicroseconds(
      std::numeric_limits<std::int64_t>::max() - 2);
  EXPECT_FALSE(
      resolver->ParseIndex(location, "video", bytes, penumbra::SharedBytes())
          .ok());
}

struct WebmFile {
  std::vector<std::uint8_t> init;
  std::vector<std::uint8_t> cues;
  demux::test::BuiltMkv built;
  IndexLocation location;
};

demux::test::MkvFileSpec WebmSpec(bool cues_at_end) {
  demux::test::MkvTrackSpec track;
  track.number = 1;
  track.codec = demux::test::MkvTestCodec::kVp9;
  demux::test::MkvFileSpec spec;
  spec.tracks = {track};
  spec.cues = true;
  spec.cues_at_end = cues_at_end;
  spec.duration = 5500.0;
  for (int index = 0; index < 3; ++index) {
    demux::test::MkvClusterSpec cluster;
    cluster.timestamp = static_cast<std::uint64_t>(index) * 2000;
    demux::test::MkvBlockSpec block;
    block.frames = {demux::test::FrameBytes(1, index, 100 + index)};
    cluster.blocks.push_back(std::move(block));
    spec.clusters.push_back(std::move(cluster));
  }
  return spec;
}

std::vector<std::uint8_t> Span(const std::vector<std::uint8_t>& bytes,
                               std::uint64_t begin, std::uint64_t end) {
  return {bytes.begin() + static_cast<std::ptrdiff_t>(begin),
          bytes.begin() + static_cast<std::ptrdiff_t>(end)};
}

IndexLocation WebmLocation(std::uint64_t cues_offset, std::size_t cues_size,
                           std::size_t init_size) {
  IndexLocation location =
      Location(static_cast<std::int64_t>(cues_offset),
               static_cast<std::int64_t>(cues_size), false);
  location.uri = "video.webm";
  location.init_section = manifest::InitSection{
      .uri = "video.webm",
      .byte_range = ByteRange{.offset = 0,
                              .length = static_cast<std::int64_t>(init_size)},
      .key_index = std::nullopt};
  return location;
}

WebmFile BuildWebm(const demux::test::MkvFileSpec& spec) {
  WebmFile file;
  file.built = demux::test::BuildMkv(spec);
  const auto& bytes = file.built.bytes;
  const std::uint64_t cues = file.built.cues_offset;
  const std::uint64_t first = file.built.first_cluster_offset;
  file.init = Span(bytes, 0, spec.cues_at_end ? first : cues);
  file.cues = Span(bytes, cues, spec.cues_at_end ? bytes.size() : first);
  file.location = WebmLocation(cues, file.cues.size(), file.init.size());
  return file;
}

auto Resolve(const IndexLocation& location,
             const std::vector<std::uint8_t>& cues,
             const std::vector<std::uint8_t>& init) {
  return CreateDashIndexResolver()->ParseIndex(
      location, "https://example.test/video.webm",
      penumbra::SharedBytes::Copy(cues), penumbra::SharedBytes::Copy(init));
}

void ExpectWebmSegments(const WebmFile& file, std::uint64_t last_end) {
  const auto index = Resolve(file.location, file.cues, file.init);
  ASSERT_TRUE(index.ok()) << index.status();
  ASSERT_EQ((*index)->size(), 3U);
  ASSERT_EQ((*index)->InitSections().size(), 1U);
  EXPECT_EQ((*index)->InitSections()[0], *file.location.init_section);
  const std::vector<std::int64_t> starts = {0, 2'000'000, 4'000'000};
  const std::vector<std::int64_t> durations = {2'000'000, 2'000'000, 1'500'000};
  for (std::size_t i = 0; i < 3; ++i) {
    const auto segment = (*index)->At(i);
    const std::uint64_t offset = file.built.cluster_offsets[i];
    const std::uint64_t end =
        i < 2 ? file.built.cluster_offsets[i + 1] : last_end;
    EXPECT_EQ(segment.start.InMicroseconds(), starts[i]);
    EXPECT_EQ(segment.duration.InMicroseconds(), durations[i]);
    EXPECT_EQ(segment.uri, "https://example.test/video.webm");
    EXPECT_EQ(segment.init_index, 0U);
    ASSERT_TRUE(segment.byte_range.has_value());
    EXPECT_EQ(segment.byte_range->offset, static_cast<std::int64_t>(offset));
    EXPECT_EQ(segment.byte_range->length,
              static_cast<std::int64_t>(end - offset));
  }
}

TEST(DashIndexResolverTest, KeepsAWebmIndexRelativeToItsBaseUrl) {
  WebmFile file = BuildWebm(WebmSpec(true));
  file.location.uri = std::string(manifest::kBaseUrlReference);
  for (const std::string_view source : {"#", "video.webm"}) {
    SCOPED_TRACE(source);
    file.location.init_section->uri = std::string(source);
    const auto index = Resolve(file.location, file.cues, file.init);
    ASSERT_TRUE(index.ok()) << index.status();
    ASSERT_EQ((*index)->size(), 3U);
    for (std::size_t position = 0; position < (*index)->size(); ++position) {
      EXPECT_EQ((*index)->At(position).uri, manifest::kBaseUrlReference);
    }
  }
  file.location.init_section->uri = "other.webm";
  EXPECT_FALSE(Resolve(file.location, file.cues, file.init).ok());
}

TEST(DashIndexResolverTest, AsksForTheInitializationOfAWebmIndexOnly) {
  const WebmFile file = BuildWebm(WebmSpec(true));
  const auto resolver = CreateDashIndexResolver();
  EXPECT_TRUE(
      resolver->NeedsInitSection(penumbra::SharedBytes::Copy(file.cues)));
  EXPECT_FALSE(resolver->NeedsInitSection(penumbra::SharedBytes::Copy(Sidx())));
  EXPECT_FALSE(
      resolver->NeedsInitSection(penumbra::SharedBytes::Copy(file.init)));
  EXPECT_FALSE(resolver->NeedsInitSection(penumbra::SharedBytes()));
}

TEST(DashIndexResolverTest, IndexesWebmClustersWithCuesBeforeThem) {
  const WebmFile file = BuildWebm(WebmSpec(false));
  ExpectWebmSegments(file, file.built.bytes.size());
}

TEST(DashIndexResolverTest, IndexesWebmClustersWithCuesAfterThem) {
  const WebmFile file = BuildWebm(WebmSpec(true));
  ExpectWebmSegments(file, file.built.cues_offset);
}

TEST(DashIndexResolverTest, TakesTheLastClusterEndFromCuesWhenSizeIsUnknown) {
  auto spec = WebmSpec(true);
  spec.unknown_segment_size = true;
  const WebmFile file = BuildWebm(spec);
  ExpectWebmSegments(file, file.built.cues_offset);
}

TEST(DashIndexResolverTest, CannotBoundTheLastClusterOfAnOpenWebmFile) {
  auto spec = WebmSpec(false);
  spec.unknown_segment_size = true;
  const WebmFile file = BuildWebm(spec);
  EXPECT_EQ(Resolve(file.location, file.cues, file.init).status().code(),
            absl::StatusCode::kUnimplemented);
}

TEST(DashIndexResolverTest, MapsWebmTimesToThePeriodTimeline) {
  WebmFile file = BuildWebm(WebmSpec(true));
  file.location.period_start =
      penumbra::MediaTime::FromMicroseconds(10'000'000);
  file.location.timescale = 2;
  file.location.presentation_time_offset = 1;
  const auto index = Resolve(file.location, file.cues, file.init);
  ASSERT_TRUE(index.ok()) << index.status();
  EXPECT_EQ((*index)->At(0).start.InMicroseconds(), 9'500'000);
  EXPECT_EQ((*index)->At(2).start.InMicroseconds(), 13'500'000);
  EXPECT_EQ((*index)->End().InMicroseconds(), 15'000'000);
}

struct Cue {
  std::uint64_t time;
  std::uint64_t track;
  std::uint64_t position;
};

std::vector<std::uint8_t> CuesBytes(const std::vector<Cue>& cues) {
  demux::test::Bytes payload;
  for (const Cue& cue : cues) {
    demux::test::Bytes positions =
        demux::test::UintElement(demux::kIdCueTrack, cue.track);
    const auto cluster =
        demux::test::UintElement(demux::kIdCueClusterPosition, cue.position);
    positions.insert(positions.end(), cluster.begin(), cluster.end());
    demux::test::Bytes point =
        demux::test::UintElement(demux::kIdCueTime, cue.time);
    const auto wrapped =
        demux::test::Element(demux::kIdCueTrackPositions, positions);
    point.insert(point.end(), wrapped.begin(), wrapped.end());
    const auto element = demux::test::Element(demux::kIdCuePoint, point);
    payload.insert(payload.end(), element.begin(), element.end());
  }
  return demux::test::Element(demux::kIdCues, payload);
}

auto ResolveCues(const WebmFile& file, const std::vector<Cue>& cues) {
  const auto bytes = CuesBytes(cues);
  auto location =
      WebmLocation(file.built.cues_offset, bytes.size(), file.init.size());
  return Resolve(location, bytes, file.init);
}

std::uint64_t RelativeCluster(const WebmFile& file, std::size_t index) {
  return file.built.cluster_offsets[index] - file.built.segment_data_start;
}

TEST(DashIndexResolverTest, MergesWebmCuesThatShareAClusterOrATime) {
  const WebmFile file = BuildWebm(WebmSpec(true));
  const auto first = RelativeCluster(file, 0);
  const auto second = RelativeCluster(file, 1);
  const auto third = RelativeCluster(file, 2);
  const auto index =
      ResolveCues(file, {{.time = 0, .track = 1, .position = first},
                         {.time = 10, .track = 2, .position = first},
                         {.time = 2000, .track = 1, .position = second},
                         {.time = 2000, .track = 2, .position = third}});
  ASSERT_TRUE(index.ok()) << index.status();
  ASSERT_EQ((*index)->size(), 2U);
  EXPECT_EQ((*index)->At(1).byte_range->offset,
            static_cast<std::int64_t>(file.built.cluster_offsets[1]));
  EXPECT_EQ((*index)->At(1).byte_range->length,
            static_cast<std::int64_t>(file.built.cues_offset -
                                      file.built.cluster_offsets[1]));
}

TEST(DashIndexResolverTest, RejectsMalformedWebmCues) {
  const WebmFile file = BuildWebm(WebmSpec(true));
  const auto first = RelativeCluster(file, 0);
  const auto second = RelativeCluster(file, 1);
  const std::vector<std::vector<Cue>> bad = {
      {},
      {{.time = 0, .track = 1, .position = second},
       {.time = 2000, .track = 1, .position = first}},
      {{.time = 2000, .track = 1, .position = first},
       {.time = 0, .track = 1, .position = second}},
      {{.time = 0, .track = 1, .position = file.built.bytes.size()}},
      {{.time = 0,
        .track = 1,
        .position = std::numeric_limits<std::uint64_t>::max() - 1}},
      {{.time = std::numeric_limits<std::uint64_t>::max() - 1,
        .track = 1,
        .position = first}},
      {{.time = 6000, .track = 1, .position = first}},
  };
  for (std::size_t i = 0; i < bad.size(); ++i) {
    SCOPED_TRACE(i);
    const auto result = ResolveCues(file, bad[i]);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), absl::StatusCode::kDataLoss);
  }
}

TEST(DashIndexResolverTest, RejectsTruncatedAndTrailingWebmCueBytes) {
  WebmFile file = BuildWebm(WebmSpec(true));
  for (std::size_t size = 4; size < file.cues.size(); ++size) {
    const auto cut = Span(file.cues, 0, size);
    auto location =
        WebmLocation(file.built.cues_offset, cut.size(), file.init.size());
    EXPECT_FALSE(Resolve(location, cut, file.init).ok()) << size;
  }
  file.cues.push_back(0);
  file.location =
      WebmLocation(file.built.cues_offset, file.cues.size(), file.init.size());
  EXPECT_TRUE(Resolve(file.location, file.cues, file.init).ok());
  file.location.index_range_exact = true;
  EXPECT_EQ(Resolve(file.location, file.cues, file.init).status().code(),
            absl::StatusCode::kDataLoss);
}

TEST(DashIndexResolverTest, RequiresALeadingWebmInitializationRange) {
  const WebmFile file = BuildWebm(WebmSpec(true));
  std::vector<IndexLocation> locations(4, file.location);
  locations[0].init_section.reset();
  locations[1].init_section->byte_range.reset();
  locations[2].init_section->byte_range->offset = 1;
  locations[3].init_section->uri = "header.webm";
  for (const IndexLocation& location : locations) {
    EXPECT_EQ(Resolve(location, file.cues, file.init).status().code(),
              absl::StatusCode::kUnimplemented);
  }
  EXPECT_EQ(Resolve(file.location, file.cues, {}).status().code(),
            absl::StatusCode::kDataLoss);
}

TEST(DashIndexResolverTest, RejectsMalformedWebmInitialization) {
  const WebmFile file = BuildWebm(WebmSpec(true));
  const auto resolve = [&file](const std::vector<std::uint8_t>& init) {
    auto location =
        WebmLocation(file.built.cues_offset, file.cues.size(), init.size());
    return Resolve(location, file.cues, init);
  };
  auto spec = WebmSpec(true);
  spec.duration.reset();
  EXPECT_FALSE(resolve(BuildWebm(spec).init).ok());
  spec = WebmSpec(true);
  spec.duration = 1e300;
  EXPECT_FALSE(resolve(BuildWebm(spec).init).ok());
  spec = WebmSpec(true);
  spec.omit_header = true;
  EXPECT_FALSE(resolve(BuildWebm(spec).init).ok());
  EXPECT_FALSE(
      resolve(Span(file.init, 0, file.built.segment_data_start - 12)).ok());
  EXPECT_FALSE(resolve(Span(file.init, 0, file.built.segment_data_start)).ok());
  for (std::size_t size = 1; size < file.init.size(); ++size) {
    static_cast<void>(resolve(Span(file.init, 0, size)));
  }
}

}
}
