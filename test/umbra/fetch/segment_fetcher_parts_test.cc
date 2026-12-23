#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/strings/str_cat.h"
#include "absl/time/time.h"
#include "fake_network.h"
#include "fetch_test_support.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/shared_bytes.h"
#include "umbra/fetch/fetch_types.h"
#include "umbra/fetch/segment_fetcher.h"
#include "umbra/manifest/segment.h"
#include "umbra/manifest/segment_index.h"

namespace umbra::fetch::test {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::SizeIs;

constexpr int64_t kSegmentSeconds = 4;
constexpr size_t kPartsPerSegment = 4;
constexpr int64_t kPartBytes = 1000;

struct PartOptions {
  bool byte_ranges = false;
  std::vector<size_t> independent = {0};
  std::vector<size_t> gaps;
};

struct Playlist {
  size_t complete = 2;
  size_t open_parts = 0;
  std::optional<manifest::HlsPreloadHint> hint;
  PartOptions parts;
};

std::string SegmentUri(int64_t sequence) {
  return absl::StrCat("https://cdn.test/seg", sequence, ".m4s");
}

std::string PartUri(int64_t sequence, size_t part, const PartOptions& options) {
  return options.byte_ranges ? SegmentUri(sequence)
                             : absl::StrCat("https://cdn.test/seg", sequence,
                                            ".part", part, ".m4s");
}

bool Contains(const std::vector<size_t>& values, size_t value) {
  return std::ranges::count(values, value) > 0;
}

std::vector<manifest::HlsPart> MakeParts(int64_t sequence, size_t count,
                                         const PartOptions& options) {
  std::vector<manifest::HlsPart> parts;
  for (size_t part = 0; part < count; ++part) {
    manifest::HlsPart value;
    value.uri = PartUri(sequence, part, options);
    value.duration = penumbra::TimeDelta::FromSeconds(1);
    if (options.byte_ranges) {
      value.byte_range =
          manifest::ByteRange{.offset = static_cast<int64_t>(part) * kPartBytes,
                              .length = kPartBytes};
    }
    value.independent = Contains(options.independent, part);
    value.gap = Contains(options.gaps, part);
    parts.push_back(std::move(value));
  }
  return parts;
}

manifest::HlsPreloadHint Hint(int64_t sequence, size_t part) {
  manifest::HlsPreloadHint hint;
  hint.type = "PART";
  hint.uri = PartUri(sequence, part, PartOptions());
  return hint;
}

std::shared_ptr<const manifest::SegmentIndex> MakePartIndex(
    const Playlist& playlist, bool sample_aes = false) {
  manifest::ExplicitSegmentIndexParameters parameters;
  parameters.first_sequence_number = 0;
  if (sample_aes) {
    manifest::KeyReference key;
    key.method = manifest::KeyMethod::kSampleAes;
    key.uri = "https://cdn.test/key.bin";
    key.key_format = "identity";
    parameters.key_references.push_back(std::move(key));
  }
  for (size_t i = 0; i < playlist.complete; ++i) {
    const auto sequence = static_cast<int64_t>(i);
    manifest::Segment segment;
    segment.sequence_number = sequence;
    segment.start = Seconds(sequence * kSegmentSeconds);
    segment.duration = penumbra::TimeDelta::FromSeconds(kSegmentSeconds);
    segment.uri = SegmentUri(sequence);
    segment.hls_parts = MakeParts(sequence, kPartsPerSegment, playlist.parts);
    parameters.segments.push_back(std::move(segment));
  }
  if (playlist.open_parts > 0 || playlist.hint.has_value()) {
    const auto sequence = static_cast<int64_t>(playlist.complete);
    manifest::HlsOpenSegment open;
    open.segment.sequence_number = sequence;
    open.segment.start = Seconds(sequence * kSegmentSeconds);
    open.segment.duration = penumbra::TimeDelta::FromSeconds(
        static_cast<int64_t>(playlist.open_parts));
    open.segment.hls_parts =
        MakeParts(sequence, playlist.open_parts, playlist.parts);
    open.part_hint = playlist.hint;
    parameters.open_segment = std::move(open);
  }
  auto index = manifest::ExplicitSegmentIndex::Create(std::move(parameters));
  EXPECT_TRUE(index.ok()) << index.status();
  return index.ok() ? *index : nullptr;
}

penumbra::test::HttpScript PartScript(int status = 200) {
  penumbra::test::HttpScript script;
  script.status = status;
  script.request_start = absl::ZeroDuration();
  script.response_start = absl::Milliseconds(10);
  absl::Duration arrival = absl::Milliseconds(10);
  for (int i = 0; i < 2; ++i) {
    arrival += absl::Milliseconds(10);
    penumbra::HttpChunk chunk;
    chunk.data = penumbra::SharedBytes::Adopt(
        std::vector<uint8_t>(static_cast<size_t>(kPartBytes) / 2, 7));
    chunk.arrival_time = arrival;
    script.chunks.push_back(std::move(chunk));
  }
  script.completion = arrival;
  return script;
}

class PartFixture {
 public:
  explicit PartFixture(const FetchConfig& config = {}) {
    fixture.sink->partial_segments = true;
    EXPECT_TRUE(fixture.transport->SetScript(PartScript()).ok());
    fixture.policy->Set(Seconds(60), Seconds(60));
    fixture.Create(config);
  }

  void Start(const Playlist& playlist, MediaTime position,
             bool sample_aes = false) {
    StartIndex(MakePartIndex(playlist, sample_aes), position);
  }

  void StartIndex(std::shared_ptr<const manifest::SegmentIndex> index,
                  MediaTime position) {
    fixture.Run([this, position] { fixture.fetcher->Seek(position); });
    fixture.Select(StreamKind::kVideo,
                   MakeTrack("video", StreamKind::kVideo, std::move(index)),
                   SwitchMode::kAfterInFlight, true);
    fixture.Settle();
  }

  void Update(const Playlist& playlist) {
    fixture.Run([this, playlist] {
      EXPECT_TRUE(fixture.fetcher
                      ->UpdateTrack(StreamKind::kVideo,
                                    MakeTrack("video", StreamKind::kVideo,
                                              MakePartIndex(playlist)),
                                    true)
                      .ok());
    });
    fixture.Settle();
  }

  [[nodiscard]] std::vector<std::string> Requests() const {
    std::vector<std::string> result;
    for (const std::string& line : fixture.Log()) {
      result.push_back(
          line.substr(std::string("media https://cdn.test/").size()));
    }
    return result;
  }

  Fixture fixture;
};

TEST(SegmentFetcherPartsTest, OpenSegmentPartsArriveAsChunksOfOneSegment) {
  PartFixture test;
  test.Start(
      {.complete = 2, .open_parts = 2, .hint = std::nullopt, .parts = {}},
      Seconds(0));
  EXPECT_THAT(test.Requests(), ElementsAre("seg0.m4s", "seg1.m4s",
                                           "seg2.part0.m4s", "seg2.part1.m4s"));
  EXPECT_THAT(test.fixture.sink->MediaSequences(StreamKind::kVideo),
              ElementsAre(0, 1));
  EXPECT_THAT(test.fixture.sink->media_chunk_offsets,
              ElementsAre(0, 500, 1000, 1500));
  ASSERT_THAT(test.fixture.sink->media_chunk_segments, SizeIs(4));
  for (const manifest::Segment& segment :
       test.fixture.sink->media_chunk_segments) {
    EXPECT_EQ(segment.sequence_number, 2);
    EXPECT_EQ(segment.start, Seconds(8));
  }
  EXPECT_EQ(test.fixture.State(StreamKind::kVideo),
            LoaderState::kWaitingForAvailability);

  test.Update(
      {.complete = 3, .open_parts = 0, .hint = std::nullopt, .parts = {}});
  EXPECT_THAT(test.Requests(), ElementsAre("seg0.m4s", "seg1.m4s",
                                           "seg2.part0.m4s", "seg2.part1.m4s",
                                           "seg2.part2.m4s", "seg2.part3.m4s"));
  EXPECT_THAT(test.fixture.sink->media_chunk_offsets,
              ElementsAre(0, 500, 1000, 1500, 2000, 2500, 3000, 3500));
  EXPECT_THAT(test.fixture.sink->MediaSequences(StreamKind::kVideo),
              ElementsAre(0, 1, 2));
  EXPECT_THAT(test.fixture.sink->errors, IsEmpty());
}

TEST(SegmentFetcherPartsTest, CompleteSegmentsAreFetchedWholeAfterTheParts) {
  PartFixture test;
  test.Start(
      {.complete = 1, .open_parts = 4, .hint = std::nullopt, .parts = {}},
      Seconds(4));
  test.Update(
      {.complete = 3, .open_parts = 1, .hint = std::nullopt, .parts = {}});
  EXPECT_THAT(test.Requests(),
              ElementsAre("seg1.part0.m4s", "seg1.part1.m4s", "seg1.part2.m4s",
                          "seg1.part3.m4s", "seg2.m4s", "seg3.part0.m4s"));
  EXPECT_THAT(test.fixture.sink->MediaSequences(StreamKind::kVideo),
              ElementsAre(1, 2));
}

TEST(SegmentFetcherPartsTest, SinkWithoutPartSupportWaitsForWholeSegments) {
  PartFixture test;
  test.fixture.sink->partial_segments = false;
  test.Start({.complete = 1, .open_parts = 3, .hint = Hint(1, 3), .parts = {}},
             Seconds(0));
  EXPECT_THAT(test.Requests(), ElementsAre("seg0.m4s"));
  EXPECT_THAT(test.fixture.sink->media_chunk_offsets, IsEmpty());
  EXPECT_EQ(test.fixture.State(StreamKind::kVideo),
            LoaderState::kWaitingForAvailability);
}

penumbra::test::HttpScript KeySizedScript() {
  penumbra::test::HttpScript script = PartScript();
  for (penumbra::HttpChunk& chunk : script.chunks) {
    chunk.data = penumbra::SharedBytes::Adopt(std::vector<uint8_t>(8, 7));
  }
  return script;
}

std::vector<uint8_t> FilledIv(uint8_t value) {
  std::vector<uint8_t> iv(16, value);
  return iv;
}

std::shared_ptr<const manifest::SegmentIndex> SampleAesPartIndex(
    const std::vector<uint32_t>& open_part_keys,
    std::optional<manifest::HlsPreloadHint> hint) {
  manifest::ExplicitSegmentIndexParameters parameters;
  parameters.first_sequence_number = 0;
  for (uint8_t key = 0; key < 2; ++key) {
    manifest::KeyReference reference;
    reference.method = manifest::KeyMethod::kSampleAes;
    reference.uri = absl::StrCat("https://cdn.test/key", key, ".bin");
    reference.key_format = "identity";
    reference.iv = FilledIv(static_cast<uint8_t>(key + 1));
    parameters.key_references.push_back(std::move(reference));
  }
  manifest::Segment complete;
  complete.sequence_number = 0;
  complete.start = Seconds(0);
  complete.duration = penumbra::TimeDelta::FromSeconds(kSegmentSeconds);
  complete.uri = SegmentUri(0);
  complete.key_index = 0;
  complete.hls_parts = MakeParts(0, kPartsPerSegment, PartOptions());
  for (manifest::HlsPart& part : complete.hls_parts) {
    part.key_index = 0;
  }
  parameters.segments.push_back(std::move(complete));
  manifest::HlsOpenSegment open;
  open.segment.sequence_number = 1;
  open.segment.start = Seconds(kSegmentSeconds);
  open.segment.duration = penumbra::TimeDelta::FromSeconds(
      static_cast<int64_t>(open_part_keys.size()));
  open.segment.hls_parts = MakeParts(1, open_part_keys.size(), PartOptions());
  for (size_t part = 0; part < open_part_keys.size(); ++part) {
    open.segment.hls_parts[part].key_index = open_part_keys[part];
  }
  open.segment.key_index = open_part_keys.empty() ? 0U : open_part_keys.back();
  open.part_hint = std::move(hint);
  parameters.open_segment = std::move(open);
  auto index = manifest::ExplicitSegmentIndex::Create(std::move(parameters));
  EXPECT_TRUE(index.ok()) << index.status();
  return index.ok() ? *index : nullptr;
}

std::vector<std::string> RequestedUrls(const Fixture& fixture) {
  std::vector<std::string> urls;
  for (const penumbra::HttpRequest& request : fixture.transport->Requests()) {
    urls.push_back(request.url.substr(std::string("https://cdn.test/").size()));
  }
  return urls;
}

std::vector<std::vector<uint8_t>> ChunkIvs(const RecordingSink& sink) {
  std::vector<std::vector<uint8_t>> ivs;
  ivs.reserve(sink.media_chunk_sample_aes.size());
  for (const std::optional<SampleAesKey>& key : sink.media_chunk_sample_aes) {
    ivs.push_back(key.has_value() ? key->iv : std::vector<uint8_t>());
  }
  return ivs;
}

TEST(SegmentFetcherPartsTest, SampleAesPartsArriveAsChunksCarryingTheirKey) {
  PartFixture test;
  ASSERT_TRUE(test.fixture.transport->SetScript(KeySizedScript()).ok());
  test.StartIndex(SampleAesPartIndex({0, 0}, Hint(1, 2)), Seconds(4));
  EXPECT_THAT(RequestedUrls(test.fixture),
              ElementsAre("key0.bin", "seg1.part0.m4s", "seg1.part1.m4s",
                          "seg1.part2.m4s"));
  EXPECT_THAT(test.fixture.sink->media_chunk_offsets,
              ElementsAre(0, 8, 16, 24, 32, 40));
  ASSERT_THAT(test.fixture.sink->media_chunk_sample_aes, SizeIs(6));
  for (const std::optional<SampleAesKey>& key :
       test.fixture.sink->media_chunk_sample_aes) {
    ASSERT_TRUE(key.has_value());
    EXPECT_EQ(key->method, manifest::KeyMethod::kSampleAes);
    EXPECT_EQ(key->iv, FilledIv(1));
    EXPECT_EQ(
        std::vector<uint8_t>(key->key.span().begin(), key->key.span().end()),
        std::vector<uint8_t>(16, 7));
  }
  EXPECT_THAT(test.fixture.sink->errors, IsEmpty());
}

TEST(SegmentFetcherPartsTest, AKeyChangeBetweenPartsReachesTheSinkMidSegment) {
  PartFixture test;
  ASSERT_TRUE(test.fixture.transport->SetScript(KeySizedScript()).ok());
  test.StartIndex(SampleAesPartIndex({0, 1}, Hint(1, 2)), Seconds(4));
  EXPECT_THAT(RequestedUrls(test.fixture),
              ElementsAre("key0.bin", "key1.bin", "seg1.part0.m4s",
                          "seg1.part1.m4s", "seg1.part2.m4s"));
  ASSERT_THAT(test.fixture.sink->media_chunk_segments, SizeIs(6));
  for (const manifest::Segment& segment :
       test.fixture.sink->media_chunk_segments) {
    EXPECT_EQ(segment.sequence_number, 1);
  }
  EXPECT_THAT(ChunkIvs(*test.fixture.sink),
              ElementsAre(FilledIv(1), FilledIv(1), FilledIv(2), FilledIv(2),
                          FilledIv(2), FilledIv(2)));
  EXPECT_THAT(test.fixture.sink->errors, IsEmpty());
}

TEST(SegmentFetcherPartsTest, HintedPartIsRequestedBeforeThePlaylistListsIt) {
  PartFixture test;
  test.Start({.complete = 1, .open_parts = 1, .hint = Hint(1, 1), .parts = {}},
             Seconds(4));
  EXPECT_THAT(test.Requests(), ElementsAre("seg1.part0.m4s", "seg1.part1.m4s"));
  EXPECT_THAT(test.fixture.sink->media_chunk_offsets,
              ElementsAre(0, 500, 1000, 1500));

  test.Update(
      {.complete = 1, .open_parts = 2, .hint = Hint(1, 2), .parts = {}});
  EXPECT_THAT(test.Requests(), ElementsAre("seg1.part0.m4s", "seg1.part1.m4s",
                                           "seg1.part2.m4s"));

  test.Update(
      {.complete = 2, .open_parts = 0, .hint = Hint(2, 0), .parts = {}});
  EXPECT_THAT(test.Requests(),
              ElementsAre("seg1.part0.m4s", "seg1.part1.m4s", "seg1.part2.m4s",
                          "seg1.part3.m4s", "seg2.part0.m4s"));
  EXPECT_THAT(test.fixture.sink->MediaSequences(StreamKind::kVideo),
              ElementsAre(1));
  ASSERT_THAT(test.fixture.sink->media_chunk_segments, SizeIs(10));
  EXPECT_EQ(test.fixture.sink->media_chunk_segments.back().sequence_number, 2);
  EXPECT_EQ(test.fixture.sink->media_chunk_offsets.back(), 500U);
  EXPECT_THAT(test.fixture.sink->errors, IsEmpty());
}

TEST(SegmentFetcherPartsTest, PreloadHintsCanBeTurnedOff) {
  FetchConfig config;
  config.hls_preload_hints = false;
  PartFixture test(config);
  test.Start({.complete = 1, .open_parts = 1, .hint = Hint(1, 1), .parts = {}},
             Seconds(4));
  EXPECT_THAT(test.Requests(), ElementsAre("seg1.part0.m4s"));
  test.Update(
      {.complete = 1, .open_parts = 2, .hint = Hint(1, 2), .parts = {}});
  EXPECT_THAT(test.Requests(), ElementsAre("seg1.part0.m4s", "seg1.part1.m4s"));
}

TEST(SegmentFetcherPartsTest, OpenEndedHintCoversLaterRangesOfItsResource) {
  PartFixture test;
  const PartOptions ranged{.byte_ranges = true, .independent = {0}, .gaps = {}};
  manifest::HlsPreloadHint hint;
  hint.type = "PART";
  hint.uri = SegmentUri(1);
  hint.byte_range_start = kPartBytes;
  ASSERT_TRUE(test.fixture.transport->SetScript(PartScript(206)).ok());
  test.Start({.complete = 1, .open_parts = 1, .hint = hint, .parts = ranged},
             Seconds(4));
  EXPECT_THAT(test.fixture.Log(),
              ElementsAre("media https://cdn.test/seg1.m4s [0+1000]",
                          "media https://cdn.test/seg1.m4s [1000+0]"));
  ASSERT_THAT(test.fixture.transport->Requests(), SizeIs(2));
  EXPECT_FALSE(test.fixture.transport->Requests()[1].range->length.has_value());
  EXPECT_THAT(test.fixture.sink->media_chunk_offsets,
              ElementsAre(0, 500, 1000, 1500));

  hint.byte_range_start = 3 * kPartBytes;
  test.Update({.complete = 1, .open_parts = 3, .hint = hint, .parts = ranged});
  EXPECT_THAT(test.fixture.Log(),
              ElementsAre("media https://cdn.test/seg1.m4s [0+1000]",
                          "media https://cdn.test/seg1.m4s [1000+0]",
                          "media https://cdn.test/seg1.m4s [2000+1000]",
                          "media https://cdn.test/seg1.m4s [3000+0]"));
  EXPECT_THAT(test.fixture.sink->media_chunk_offsets,
              ElementsAre(0, 500, 1000, 1500, 2000, 2500, 3000, 3500));
  EXPECT_THAT(test.fixture.sink->errors, IsEmpty());
}

TEST(SegmentFetcherPartsTest, GapPartsAreNeverRequested) {
  PartFixture test;
  const PartOptions gapped{
      .byte_ranges = false, .independent = {0}, .gaps = {1}};
  test.Start(
      {.complete = 1, .open_parts = 3, .hint = std::nullopt, .parts = gapped},
      Seconds(4));
  EXPECT_THAT(test.Requests(), ElementsAre("seg1.part0.m4s", "seg1.part2.m4s"));
  EXPECT_THAT(test.fixture.sink->errors, IsEmpty());
}

TEST(SegmentFetcherPartsTest, StartsAtTheLatestIndependentPart) {
  PartFixture test;
  const PartOptions options{
      .byte_ranges = false, .independent = {0, 2}, .gaps = {}};
  test.Start(
      {.complete = 1, .open_parts = 4, .hint = std::nullopt, .parts = options},
      MediaTime::FromMicroseconds(7'500'000));
  EXPECT_THAT(test.Requests(), ElementsAre("seg1.part2.m4s", "seg1.part3.m4s"));
  ASSERT_THAT(test.fixture.sink->media_chunk_segments, SizeIs(4));
  EXPECT_EQ(test.fixture.sink->media_chunk_segments.front().start, Seconds(6));
  EXPECT_EQ(test.fixture.sink->media_chunk_segments.front().sequence_number, 1);
  EXPECT_EQ(test.fixture.sink->media_chunk_offsets.front(), 0U);
}

TEST(SegmentFetcherPartsTest, StartsAtTheSegmentWithoutAnIndependentPart) {
  PartFixture test;
  test.Start(
      {.complete = 1, .open_parts = 4, .hint = std::nullopt, .parts = {}},
      MediaTime::FromMicroseconds(7'500'000));
  EXPECT_THAT(test.Requests(), ElementsAre("seg1.part0.m4s", "seg1.part1.m4s",
                                           "seg1.part2.m4s", "seg1.part3.m4s"));
}

TEST(SegmentFetcherPartsTest,
     ResumesInsideACompleteSegmentAtAnIndependentPart) {
  PartFixture test;
  const PartOptions options{
      .byte_ranges = false, .independent = {0, 2}, .gaps = {}};
  test.Start(
      {.complete = 2, .open_parts = 0, .hint = std::nullopt, .parts = options},
      MediaTime::FromMicroseconds(6'200'000));
  EXPECT_THAT(test.Requests(), ElementsAre("seg1.part2.m4s", "seg1.part3.m4s"));
  EXPECT_THAT(test.fixture.sink->MediaSequences(StreamKind::kVideo),
              ElementsAre(1));
}

TEST(SegmentFetcherPartsTest, FailedHintWaitsForThePlaylistToListThePart) {
  PartFixture test;
  test.Start(
      {.complete = 1, .open_parts = 1, .hint = std::nullopt, .parts = {}},
      Seconds(4));
  ASSERT_TRUE(test.fixture.transport->SetScript(PartScript(404)).ok());
  test.Update(
      {.complete = 1, .open_parts = 1, .hint = Hint(1, 1), .parts = {}});
  EXPECT_THAT(test.Requests(), ElementsAre("seg1.part0.m4s", "seg1.part1.m4s"));
  EXPECT_THAT(test.fixture.sink->errors, IsEmpty());
  EXPECT_EQ(test.fixture.State(StreamKind::kVideo),
            LoaderState::kWaitingForAvailability);

  ASSERT_TRUE(test.fixture.transport->SetScript(PartScript()).ok());
  test.Update(
      {.complete = 1, .open_parts = 2, .hint = std::nullopt, .parts = {}});
  EXPECT_THAT(test.Requests(), ElementsAre("seg1.part0.m4s", "seg1.part1.m4s",
                                           "seg1.part1.m4s"));
  EXPECT_THAT(test.fixture.sink->media_chunk_offsets,
              ElementsAre(0, 500, 1000, 1500));
  EXPECT_THAT(test.fixture.sink->errors, IsEmpty());
}

TEST(SegmentFetcherPartsTest,
     HintThatThePlaylistContradictsRestartsTheSegment) {
  PartFixture test;
  const PartOptions options{
      .byte_ranges = false, .independent = {0, 1}, .gaps = {}};
  manifest::HlsPreloadHint wrong;
  wrong.type = "PART";
  wrong.uri = "https://cdn.test/other.m4s";
  test.Start({.complete = 1, .open_parts = 1, .hint = wrong, .parts = options},
             Seconds(4));
  EXPECT_THAT(test.Requests(), ElementsAre("seg1.part0.m4s", "other.m4s"));
  test.Update(
      {.complete = 1, .open_parts = 2, .hint = std::nullopt, .parts = options});
  EXPECT_THAT(test.Requests(),
              ElementsAre("seg1.part0.m4s", "other.m4s", "seg1.part1.m4s"));
  ASSERT_THAT(test.fixture.sink->media_chunk_segments, SizeIs(6));
  EXPECT_EQ(test.fixture.sink->media_chunk_segments.back().start, Seconds(5));
  EXPECT_THAT(test.fixture.sink->media_chunk_offsets,
              ElementsAre(0, 500, 1000, 1500, 0, 500));
  EXPECT_THAT(test.fixture.sink->errors, IsEmpty());
}

TEST(SegmentFetcherPartsTest, HintLeftInFlightByASwitchMayFailQuietly) {
  PartFixture test;
  test.Start(
      {.complete = 1, .open_parts = 1, .hint = std::nullopt, .parts = {}},
      Seconds(4));
  ASSERT_TRUE(test.fixture.transport->SetScript(PartScript(404)).ok());
  test.fixture.Run([&test] {
    EXPECT_TRUE(test.fixture.fetcher
                    ->UpdateTrack(StreamKind::kVideo,
                                  MakeTrack("video", StreamKind::kVideo,
                                            MakePartIndex({.complete = 1,
                                                           .open_parts = 1,
                                                           .hint = Hint(1, 1),
                                                           .parts = {}})),
                                  true)
                    .ok());
  });
  EXPECT_THAT(test.Requests(), ElementsAre("seg1.part0.m4s", "seg1.part1.m4s"));
  ASSERT_TRUE(test.fixture.transport->SetScript(PartScript()).ok());
  test.fixture.Select(StreamKind::kVideo,
                      MakeTrack("video-high", StreamKind::kVideo,
                                MakePartIndex({.complete = 1,
                                               .open_parts = 1,
                                               .hint = std::nullopt,
                                               .parts = {}})),
                      SwitchMode::kAfterInFlight, true);
  test.fixture.Settle();
  EXPECT_THAT(test.fixture.sink->errors, IsEmpty());
  EXPECT_THAT(test.Requests(), ElementsAre("seg1.part0.m4s", "seg1.part1.m4s",
                                           "seg1.part0.m4s"));
  EXPECT_THAT(test.fixture.sink->MediaSequences(StreamKind::kVideo),
              ElementsAre(1));
}

TEST(SegmentFetcherPartsTest, SwitchContinuesAtAnIndependentPartOfTheNewTrack) {
  PartFixture test;
  const PartOptions options{
      .byte_ranges = false, .independent = {0, 2}, .gaps = {}};
  test.Start(
      {.complete = 1, .open_parts = 2, .hint = std::nullopt, .parts = options},
      Seconds(4));
  EXPECT_THAT(test.Requests(), ElementsAre("seg1.part0.m4s", "seg1.part1.m4s"));
  test.fixture.Select(StreamKind::kVideo,
                      MakeTrack("video-high", StreamKind::kVideo,
                                MakePartIndex({.complete = 1,
                                               .open_parts = 3,
                                               .hint = std::nullopt,
                                               .parts = options})),
                      SwitchMode::kAfterInFlight, true);
  test.fixture.Settle();
  EXPECT_THAT(test.Requests(), ElementsAre("seg1.part0.m4s", "seg1.part1.m4s",
                                           "seg1.part2.m4s"));
  EXPECT_THAT(test.fixture.sink->MediaSequences(StreamKind::kVideo),
              ElementsAre(1));
  ASSERT_THAT(test.fixture.sink->media_chunk_segments, SizeIs(6));
  EXPECT_EQ(test.fixture.sink->media_chunk_segments.back().start, Seconds(6));
  EXPECT_THAT(test.fixture.sink->media_chunk_offsets,
              ElementsAre(0, 500, 1000, 1500, 0, 500));
}

TEST(SegmentFetcherPartsTest, SwitchToAStalePlaylistWaitsForTheRefresh) {
  PartFixture test;
  const PartOptions options{
      .byte_ranges = false, .independent = {0, 2}, .gaps = {}};
  test.Start(
      {.complete = 3, .open_parts = 2, .hint = std::nullopt, .parts = options},
      Seconds(12));
  EXPECT_THAT(test.Requests(), ElementsAre("seg3.part0.m4s", "seg3.part1.m4s"));

  test.fixture.Select(StreamKind::kVideo,
                      MakeTrack("video-low", StreamKind::kVideo,
                                MakePartIndex({.complete = 1,
                                               .open_parts = 2,
                                               .hint = std::nullopt,
                                               .parts = options})),
                      SwitchMode::kAfterInFlight, true);
  test.fixture.Settle();
  EXPECT_THAT(test.Requests(), ElementsAre("seg3.part0.m4s", "seg3.part1.m4s"));

  test.fixture.Run([&test, &options] {
    EXPECT_TRUE(test.fixture.fetcher
                    ->UpdateTrack(StreamKind::kVideo,
                                  MakeTrack("video-low", StreamKind::kVideo,
                                            MakePartIndex({.complete = 3,
                                                           .open_parts = 3,
                                                           .hint = std::nullopt,
                                                           .parts = options})),
                                  true)
                    .ok());
  });
  test.fixture.Settle();
  EXPECT_THAT(test.Requests(), ElementsAre("seg3.part0.m4s", "seg3.part1.m4s",
                                           "seg3.part2.m4s"));
  EXPECT_THAT(test.fixture.sink->errors, IsEmpty());
}

TEST(SegmentFetcherPartsTest, EmergencySwitchLetsAStartedParentFinish) {
  FetchConfig config;
  config.max_media_requests_per_stream = 2;
  PartFixture test(config);
  const PartOptions options{
      .byte_ranges = false, .independent = {0}, .gaps = {}};
  test.fixture.Run([&test] { test.fixture.fetcher->Seek(Seconds(4)); });
  test.fixture.Select(StreamKind::kVideo,
                      MakeTrack("video", StreamKind::kVideo,
                                MakePartIndex({.complete = 1,
                                               .open_parts = 2,
                                               .hint = std::nullopt,
                                               .parts = options})),
                      SwitchMode::kAfterInFlight, true);
  while (test.fixture.sink->media_chunk_sizes.size() < 2 &&
         test.fixture.transport->Pump(1) > 0) {
    test.fixture.env.RunUntilIdle();
  }
  ASSERT_THAT(test.fixture.sink->media_chunk_sizes, SizeIs(2));
  test.fixture.Select(StreamKind::kVideo,
                      MakeTrack("video-high", StreamKind::kVideo,
                                MakePartIndex({.complete = 1,
                                               .open_parts = 2,
                                               .hint = std::nullopt,
                                               .parts = options})),
                      SwitchMode::kCancelInFlight, true);
  test.fixture.Settle();
  EXPECT_THAT(test.Requests(), ElementsAre("seg1.part0.m4s", "seg1.part1.m4s",
                                           "seg1.part0.m4s", "seg1.part1.m4s"));
  EXPECT_THAT(test.fixture.sink->media_chunk_tracks,
              ElementsAre("video", "video", "video", "video", "video-high",
                          "video-high", "video-high", "video-high"));
  EXPECT_THAT(test.fixture.sink->errors, IsEmpty());
}

}
}
