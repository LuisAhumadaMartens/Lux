#include "umbra/manifest/hls_delivery.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/time/time.h"
#include "gtest/gtest.h"
#include "umbra/base/time_ticks.h"
#include "umbra/manifest/hls_parser.h"

namespace umbra::manifest {
namespace {

using base::TimeTicks;

TimeTicks At(double seconds) {
  return TimeTicks::FromSinceOrigin(absl::Seconds(seconds));
}

constexpr std::string_view kBase = "https://cdn.example/live/media.m3u8";

std::string LowLatencyHeader(std::int64_t first, std::string_view control) {
  return absl::StrCat(
      "#EXTM3U\n#EXT-X-VERSION:9\n#EXT-X-TARGETDURATION:4\n"
      "#EXT-X-PART-INF:PART-TARGET=1.0\n#EXT-X-SERVER-CONTROL:",
      control, "\n#EXT-X-MEDIA-SEQUENCE:", first, "\n");
}

std::string Segment(std::int64_t sequence) {
  return absl::StrCat("#EXTINF:4.0,\nseg", sequence, ".m4s\n");
}

std::string Part(std::int64_t sequence, std::int64_t part) {
  return absl::StrCat("#EXT-X-PART:DURATION=1.0,URI=\"seg", sequence, ".", part,
                      ".m4s\"\n");
}

std::string Playlist(std::int64_t first, std::int64_t count,
                     std::int64_t trailing_parts, std::string_view control) {
  std::string text = LowLatencyHeader(first, control);
  for (std::int64_t index = 0; index < count; ++index) {
    text += Segment(first + index);
  }
  for (std::int64_t part = 0; part < trailing_parts; ++part) {
    text += Part(first + count, part);
  }
  return text;
}

TEST(HlsDeliverySummaryTest, ReadsLowLatencyFields) {
  const std::string text =
      Playlist(10, 3, 2,
               "CAN-BLOCK-RELOAD=YES,CAN-SKIP-UNTIL=24.0,"
               "CAN-SKIP-DATERANGES=YES,PART-HOLD-BACK=3.0");
  const auto summary = SummarizeHlsPlaylist(text);
  ASSERT_TRUE(summary.ok()) << summary.status();
  EXPECT_EQ(summary->media_sequence, 10);
  EXPECT_EQ(summary->segment_count, 3);
  EXPECT_EQ(summary->trailing_parts, 2);
  EXPECT_EQ(summary->NextSequence(), 13);
  EXPECT_TRUE(summary->can_block_reload);
  EXPECT_TRUE(summary->can_skip_date_ranges);
  EXPECT_EQ(summary->can_skip_until, absl::Seconds(24));
  EXPECT_EQ(summary->target_duration, absl::Seconds(4));
  EXPECT_EQ(summary->part_target, absl::Seconds(1));
  EXPECT_FALSE(summary->has_skip);
  EXPECT_FALSE(summary->ended);
}

TEST(HlsDeliverySummaryTest, CountsSkippedSegmentsInTheNextSequence) {
  const auto summary = SummarizeHlsPlaylist(
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:100\n"
      "#EXT-X-SKIP:SKIPPED-SEGMENTS=20\n#EXTINF:4,\ns120.ts\n#EXT-X-ENDLIST\n");
  ASSERT_TRUE(summary.ok()) << summary.status();
  EXPECT_TRUE(summary->has_skip);
  EXPECT_TRUE(summary->ended);
  EXPECT_EQ(summary->skipped_segments, 20);
  EXPECT_EQ(summary->NextSequence(), 121);
}

TEST(HlsDeliverySummaryTest, SaturatesTheNextSequenceAtTheLargestValue) {
  const auto summary = SummarizeHlsPlaylist(
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n"
      "#EXT-X-MEDIA-SEQUENCE:9223372036854775807\n"
      "#EXTINF:4,\ns0.ts\n#EXTINF:4,\ns1.ts\n");
  ASSERT_TRUE(summary.ok()) << summary.status();
  EXPECT_EQ(summary->NextSequence(), std::numeric_limits<std::int64_t>::max());
}

TEST(HlsDeliverySummaryTest, ResetsTrailingPartsAtEachSegment) {
  const auto summary = SummarizeHlsPlaylist(
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:0\n" +
      Part(0, 0) + Part(0, 1) + Segment(0) + Part(1, 0));
  ASSERT_TRUE(summary.ok()) << summary.status();
  EXPECT_EQ(summary->segment_count, 1);
  EXPECT_EQ(summary->trailing_parts, 1);
}

TEST(HlsDeliverySummaryTest, RejectsMalformedValues) {
  for (const std::string_view bad :
       {"#EXT-X-MEDIA-SEQUENCE:-1", "#EXT-X-MEDIA-SEQUENCE:abc",
        "#EXT-X-TARGETDURATION:nan", "#EXT-X-PART-INF:PART-TARGET=-1",
        "#EXT-X-SERVER-CONTROL:CAN-SKIP-UNTIL=inf",
        "#EXT-X-SKIP:SKIPPED-SEGMENTS=-3", "#EXT-X-SKIP:FOO=1"}) {
    EXPECT_FALSE(
        SummarizeHlsPlaylist(absl::StrCat("#EXTM3U\n", bad, "\n")).ok())
        << bad;
  }
}

TEST(HlsDeliveryDirectivesTest, StripsOnlyDeliveryDirectives) {
  EXPECT_EQ(StripHlsDeliveryDirectives(
                "https://h/p.m3u8?a=1&_HLS_msn=4&_HLS_part=2&_HLS_skip=YES"
                "&_HLS_pathway=x&b=2#frag"),
            "https://h/p.m3u8?a=1&_HLS_pathway=x&b=2#frag");
  EXPECT_EQ(StripHlsDeliveryDirectives("https://h/p.m3u8?_HLS_msn=4"),
            "https://h/p.m3u8");
  EXPECT_EQ(StripHlsDeliveryDirectives("https://h/p.m3u8"), "https://h/p.m3u8");
}

TEST(HlsDeliveryDirectivesTest, AddsDirectivesInCanonicalOrder) {
  EXPECT_EQ(
      AddHlsDeliveryDirectives(
          "https://h/p.m3u8",
          {.msn = 7, .part = 2, .skip = HlsDeliveryDirectives::Skip::kV2}),
      "https://h/p.m3u8?_HLS_msn=7&_HLS_part=2&_HLS_skip=v2");
  EXPECT_EQ(
      AddHlsDeliveryDirectives("https://h/p.m3u8?token=a#f",
                               {.msn = 7,
                                .part = std::nullopt,
                                .skip = HlsDeliveryDirectives::Skip::kYes}),
      "https://h/p.m3u8?token=a&_HLS_msn=7&_HLS_skip=YES#f");
  EXPECT_EQ(
      AddHlsDeliveryDirectives("https://h/p.m3u8?_HLS_msn=1",
                               {.msn = std::nullopt,
                                .part = std::nullopt,
                                .skip = HlsDeliveryDirectives::Skip::kNone}),
      "https://h/p.m3u8");
}

struct ModelSegment {
  bool discontinuity = false;
  int key = 0;
  int map = 1;
};

class PlaylistModel {
 public:
  PlaylistModel(std::uint32_t seed, std::size_t length) {
    std::mt19937 random(seed);
    std::uniform_int_distribution<int> percent(0, 99);
    std::uniform_int_distribution<int> pick(0, 2);
    int key = 0;
    int map = 1;
    for (std::size_t index = 0; index < length; ++index) {
      ModelSegment segment;
      if (percent(random) < 15) {
        key = pick(random);
      }
      if (percent(random) < 15) {
        map = 1 + pick(random);
      }
      segment.key = key;
      segment.map = map;
      segment.discontinuity = percent(random) < 10;
      segments_.push_back(segment);
    }
  }

  [[nodiscard]] std::vector<std::vector<std::string>> Blocks(
      std::size_t first, std::size_t last) const {
    std::vector<std::vector<std::string>> blocks;
    for (std::size_t index = first; index < last; ++index) {
      const ModelSegment& segment = segments_[index];
      const bool at_window_start = index == first;
      std::vector<std::string> lines;
      if (segment.discontinuity) {
        lines.emplace_back("#EXT-X-DISCONTINUITY");
      }
      if (at_window_start) {
        AppendWindowStartState(index, lines);
      } else {
        const int previous_key = segments_[index - 1].key;
        if (segment.key != previous_key) {
          lines.push_back(KeyLine(segment.key));
        }
        if (segment.map != segments_[index - 1].map) {
          lines.push_back(MapLine(segment.map));
        }
      }
      lines.emplace_back("#EXTINF:4.0,");
      lines.emplace_back(absl::StrCat("seg", index, ".m4s"));
      blocks.push_back(std::move(lines));
    }
    return blocks;
  }

  static std::string KeyLine(int key) {
    return key == 0 ? std::string("#EXT-X-KEY:METHOD=NONE")
                    : absl::StrCat("#EXT-X-KEY:METHOD=AES-128,URI=\"k", key,
                                   ".key\"");
  }

  static std::string MapLine(int map) {
    return absl::StrCat("#EXT-X-MAP:URI=\"init", map, ".mp4\"");
  }

  void AppendWindowStartState(std::size_t index,
                              std::vector<std::string>& lines) const {
    std::size_t declared = index;
    while (declared > 0 &&
           segments_[declared].map == segments_[declared - 1].map) {
      --declared;
    }
    const int map_key = segments_[declared].key;
    if (map_key != 0) {
      lines.push_back(KeyLine(map_key));
    }
    lines.push_back(MapLine(segments_[index].map));
    if (segments_[index].key != map_key) {
      lines.push_back(KeyLine(segments_[index].key));
    }
  }

  [[nodiscard]] std::string Full(std::size_t first, std::size_t last) const {
    return Assemble(first, Blocks(first, last), 0);
  }

  [[nodiscard]] std::string Delta(std::size_t first, std::size_t last,
                                  std::size_t skipped) const {
    return Assemble(first, Blocks(first, last), skipped);
  }

 private:
  static std::string Assemble(
      std::size_t first, const std::vector<std::vector<std::string>>& blocks,
      std::size_t skipped) {
    std::string text = absl::StrCat(
        "#EXTM3U\n#EXT-X-VERSION:9\n#EXT-X-TARGETDURATION:4\n"
        "#EXT-X-SERVER-CONTROL:CAN-SKIP-UNTIL=24.0\n#EXT-X-MEDIA-SEQUENCE:",
        first, "\n");
    if (skipped > 0) {
      absl::StrAppend(&text, "#EXT-X-SKIP:SKIPPED-SEGMENTS=", skipped, "\n");
    }
    for (std::size_t index = skipped; index < blocks.size(); ++index) {
      for (const std::string& line : blocks[index]) {
        absl::StrAppend(&text, line, "\n");
      }
    }
    return text;
  }

  std::vector<ModelSegment> segments_;
};

std::vector<std::vector<std::string>> SortedBlocks(const std::string& text) {
  std::vector<std::vector<std::string>> blocks;
  std::vector<std::string> current;
  bool in_blocks = false;
  for (const std::string_view line :
       absl::StrSplit(text, '\n', absl::SkipEmpty())) {
    if (!in_blocks &&
        (line.starts_with("#EXTINF:") || line.starts_with("#EXT-X-KEY:") ||
         line.starts_with("#EXT-X-MAP:") || line == "#EXT-X-DISCONTINUITY")) {
      in_blocks = true;
    }
    if (!in_blocks && line.front() == '#') {
      continue;
    }
    in_blocks = true;
    if (line != "#EXT-X-KEY:METHOD=NONE") {
      current.emplace_back(line);
    }
    if (line.front() != '#') {
      std::ranges::sort(current);
      blocks.push_back(std::move(current));
      current.clear();
    }
  }
  return blocks;
}

TEST(HlsDeltaMergeTest, MergedDeltaMatchesTheFullPlaylistForRandomWindows) {
  int merged_cases = 0;
  for (std::uint32_t seed = 1; seed <= 300; ++seed) {
    const PlaylistModel model(seed, 40);
    std::mt19937 random(static_cast<std::mt19937::result_type>(seed) * 7919U);
    const std::size_t held_first = random() % 8U;
    const std::size_t held_last = held_first + 6 + (random() % 10U);
    const std::size_t delta_first = held_first + (random() % 4U);
    const std::size_t delta_last = held_last + (random() % 4U);
    const std::size_t skipped =
        1 + (random() % (std::min(held_last, delta_last) - delta_first));
    const std::string held = model.Full(held_first, held_last);
    const std::string full = model.Full(delta_first, delta_last);
    const std::string delta = model.Delta(delta_first, delta_last, skipped);
    const auto merge = MergeHlsDeltaPlaylist(held, delta);
    ASSERT_TRUE(merge.ok()) << "seed " << seed << ": " << merge.status();
    ASSERT_EQ(merge->outcome, HlsDeltaMergeOutcome::kMerged)
        << "seed " << seed << "\n"
        << held << "\n"
        << delta;
    ++merged_cases;
    EXPECT_EQ(SortedBlocks(merge->text), SortedBlocks(full))
        << "seed " << seed << "\nheld:\n"
        << held << "delta:\n"
        << delta << "merged:\n"
        << merge->text << "full:\n"
        << full;
    const auto merged_index = ParseHlsMediaPlaylist(merge->text);
    const auto full_index = ParseHlsMediaPlaylist(full);
    ASSERT_TRUE(merged_index.ok()) << "seed " << seed << merged_index.status();
    ASSERT_TRUE(full_index.ok()) << "seed " << seed << full_index.status();
    EXPECT_TRUE(merged_index->index->Equals(*full_index->index))
        << "seed " << seed << "\nmerged:\n"
        << merge->text << "full:\n"
        << full;
  }
  EXPECT_EQ(merged_cases, 300);
}

TEST(HlsDeltaMergeTest, CarriesKeyAndMapDeclaredBeforeTheSplicedSegments) {
  const std::string held =
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:0\n"
      "#EXT-X-KEY:METHOD=AES-128,URI=\"k.key\"\n#EXT-X-MAP:URI=\"init.mp4\"\n"
      "#EXTINF:4,\ns0.m4s\n#EXTINF:4,\ns1.m4s\n#EXTINF:4,\ns2.m4s\n";
  const std::string delta =
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:1\n"
      "#EXT-X-SKIP:SKIPPED-SEGMENTS=2\n#EXTINF:4,\ns3.m4s\n";
  const auto merge = MergeHlsDeltaPlaylist(held, delta);
  ASSERT_TRUE(merge.ok()) << merge.status();
  ASSERT_EQ(merge->outcome, HlsDeltaMergeOutcome::kMerged);
  EXPECT_NE(merge->text.find("#EXT-X-KEY:METHOD=AES-128,URI=\"k.key\"\n"
                             "#EXT-X-MAP:URI=\"init.mp4\"\n"
                             "#EXTINF:4,\ns1.m4s"),
            std::string::npos)
      << merge->text;
  EXPECT_NE(merge->text.find("s2.m4s\n#EXTINF:4,\ns3.m4s"), std::string::npos);
}

TEST(HlsDeltaMergeTest, DoesNotCarryStateTheSplicedSegmentRedeclares) {
  const std::string held =
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:0\n"
      "#EXT-X-MAP:URI=\"a.mp4\"\n#EXTINF:4,\ns0.m4s\n"
      "#EXT-X-MAP:URI=\"b.mp4\"\n#EXTINF:4,\ns1.m4s\n";
  const std::string delta =
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:1\n"
      "#EXT-X-SKIP:SKIPPED-SEGMENTS=1\n#EXTINF:4,\ns2.m4s\n";
  const auto merge = MergeHlsDeltaPlaylist(held, delta);
  ASSERT_TRUE(merge.ok()) << merge.status();
  EXPECT_EQ(merge->text.find("a.mp4"), std::string::npos) << merge->text;
}

TEST(HlsDeltaMergeTest, ForgetsAKeyThatWasSwitchedOff) {
  const std::string held =
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:0\n"
      "#EXT-X-KEY:METHOD=AES-128,URI=\"k.key\"\n#EXTINF:4,\ns0.m4s\n"
      "#EXT-X-KEY:METHOD=NONE\n#EXTINF:4,\ns1.m4s\n#EXTINF:4,\ns2.m4s\n";
  const std::string delta =
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:1\n"
      "#EXT-X-SKIP:SKIPPED-SEGMENTS=2\n#EXTINF:4,\ns3.m4s\n";
  const auto merge = MergeHlsDeltaPlaylist(held, delta);
  ASSERT_TRUE(merge.ok()) << merge.status();
  EXPECT_EQ(merge->text.find("AES-128"), std::string::npos) << merge->text;
}

TEST(HlsDeltaMergeTest, BindsTheCarriedMapToTheKeyActiveWhenItWasDeclared) {
  const std::string held =
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:0\n"
      "#EXT-X-KEY:METHOD=AES-128,URI=\"a.key\"\n#EXT-X-MAP:URI=\"init.mp4\"\n"
      "#EXTINF:4,\ns0.m4s\n"
      "#EXT-X-KEY:METHOD=AES-128,URI=\"b.key\"\n#EXTINF:4,\ns1.m4s\n"
      "#EXTINF:4,\ns2.m4s\n";
  const std::string delta =
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:1\n"
      "#EXT-X-SKIP:SKIPPED-SEGMENTS=2\n#EXTINF:4,\ns3.m4s\n";
  const auto merge = MergeHlsDeltaPlaylist(held, delta);
  ASSERT_TRUE(merge.ok()) << merge.status();
  ASSERT_EQ(merge->outcome, HlsDeltaMergeOutcome::kMerged);
  EXPECT_NE(merge->text.find("#EXT-X-KEY:METHOD=AES-128,URI=\"a.key\"\n"
                             "#EXT-X-MAP:URI=\"init.mp4\"\n"
                             "#EXT-X-KEY:METHOD=AES-128,URI=\"b.key\"\n"
                             "#EXTINF:4,\ns1.m4s"),
            std::string::npos)
      << merge->text;
}

TEST(HlsDeltaMergeTest, ClearsAMapKeyThatWasSwitchedOffAfterTheMap) {
  const std::string held =
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:0\n"
      "#EXT-X-KEY:METHOD=AES-128,URI=\"a.key\"\n#EXT-X-MAP:URI=\"init.mp4\"\n"
      "#EXTINF:4,\ns0.m4s\n#EXT-X-KEY:METHOD=NONE\n#EXTINF:4,\ns1.m4s\n"
      "#EXTINF:4,\ns2.m4s\n";
  const std::string delta =
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:1\n"
      "#EXT-X-SKIP:SKIPPED-SEGMENTS=2\n#EXTINF:4,\ns3.m4s\n";
  const auto merge = MergeHlsDeltaPlaylist(held, delta);
  ASSERT_TRUE(merge.ok()) << merge.status();
  EXPECT_NE(merge->text.find("#EXT-X-KEY:METHOD=AES-128,URI=\"a.key\"\n"
                             "#EXT-X-MAP:URI=\"init.mp4\"\n"
                             "#EXT-X-KEY:METHOD=NONE\n#EXTINF:4,\ns1.m4s"),
            std::string::npos)
      << merge->text;
}

TEST(HlsDeltaMergeTest, ResolvesTheImplicitByteRangeOfTheFirstSplicedSegment) {
  const std::string held =
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:0\n"
      "#EXTINF:4,\n#EXT-X-BYTERANGE:100@0\ns.mp4\n"
      "#EXTINF:4,\n#EXT-X-BYTERANGE:50\ns.mp4\n"
      "#EXTINF:4,\n#EXT-X-BYTERANGE:70\ns.mp4\n";
  const std::string delta =
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:1\n"
      "#EXT-X-SKIP:SKIPPED-SEGMENTS=2\n"
      "#EXTINF:4,\n#EXT-X-BYTERANGE:30\ns.mp4\n";
  const auto merge = MergeHlsDeltaPlaylist(held, delta);
  ASSERT_TRUE(merge.ok()) << merge.status();
  ASSERT_EQ(merge->outcome, HlsDeltaMergeOutcome::kMerged);
  EXPECT_NE(merge->text.find("#EXT-X-BYTERANGE:50@100\ns.mp4"),
            std::string::npos)
      << merge->text;
  EXPECT_NE(merge->text.find("#EXT-X-BYTERANGE:70\ns.mp4"), std::string::npos);
  const auto parsed = ParseHlsMediaPlaylist(merge->text);
  EXPECT_TRUE(parsed.ok()) << parsed.status();
}

TEST(HlsDeltaMergeTest, AsksForAFullReloadWhenTheByteRangeOffsetIsUnknown) {
  const std::string held =
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:0\n"
      "#EXTINF:4,\ns0.ts\n#EXTINF:4,\n#EXT-X-BYTERANGE:50\ns.mp4\n";
  const std::string delta =
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:1\n"
      "#EXT-X-SKIP:SKIPPED-SEGMENTS=1\n#EXTINF:4,\ns2.ts\n";
  const auto merge = MergeHlsDeltaPlaylist(held, delta);
  ASSERT_TRUE(merge.ok()) << merge.status();
  EXPECT_EQ(merge->outcome, HlsDeltaMergeOutcome::kNeedsFullReload);
}

TEST(HlsDeltaMergeTest, ReportsMissingHistory) {
  const std::string delta =
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:5\n"
      "#EXT-X-SKIP:SKIPPED-SEGMENTS=3\n#EXTINF:4,\ns8.m4s\n";
  struct Case {
    std::string name;
    std::string held;
  };
  const std::vector<Case> cases = {
      {"held starts after the delta",
       "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:6\n"
       "#EXTINF:4,\ns6.m4s\n#EXTINF:4,\ns7.m4s\n#EXTINF:4,\ns8.m4s\n"},
      {"held is too short",
       "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:5\n"
       "#EXTINF:4,\ns5.m4s\n#EXTINF:4,\ns6.m4s\n"},
      {"held ends before the delta starts",
       "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:0\n"
       "#EXTINF:4,\ns0.m4s\n#EXTINF:4,\ns1.m4s\n"},
      {"held is empty", ""}};
  for (const Case& test : cases) {
    const auto merge = MergeHlsDeltaPlaylist(test.held, delta);
    ASSERT_TRUE(merge.ok()) << test.name << merge.status();
    EXPECT_EQ(merge->outcome, HlsDeltaMergeOutcome::kNeedsFullReload)
        << test.name;
  }
}

TEST(HlsDeltaMergeTest, RejectsDeltaWithoutSkipOrWithTwo) {
  EXPECT_FALSE(
      MergeHlsDeltaPlaylist("#EXTM3U\n", "#EXTM3U\n#EXTINF:4,\ns.ts\n").ok());
  EXPECT_FALSE(MergeHlsDeltaPlaylist("#EXTM3U\n",
                                     "#EXTM3U\n#EXT-X-SKIP:SKIPPED-SEGMENTS=1\n"
                                     "#EXT-X-SKIP:SKIPPED-SEGMENTS=1\n")
                   .ok());
}

TEST(HlsDeltaMergeTest, VersionTwoKeepsHeldDateRangesThatWereNotRemoved) {
  const std::string held =
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:0\n"
      "#EXT-X-DATERANGE:ID=\"a\",START-DATE=\"2026-01-01T00:00:00Z\"\n"
      "#EXT-X-DATERANGE:ID=\"b\",START-DATE=\"2026-01-01T00:00:04Z\"\n"
      "#EXT-X-DATERANGE:ID=\"c\",START-DATE=\"2026-01-01T00:00:08Z\"\n"
      "#EXTINF:4,\ns0.m4s\n#EXTINF:4,\ns1.m4s\n";
  const std::string delta =
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:0\n"
      "#EXT-X-DATERANGE:ID=\"c\",START-DATE=\"2026-01-01T00:00:08Z\"\n"
      "#EXT-X-DATERANGE:ID=\"d\",START-DATE=\"2026-01-01T00:00:12Z\"\n"
      "#EXT-X-SKIP:SKIPPED-SEGMENTS=1,RECENTLY-REMOVED-DATERANGES=\"a\"\n"
      "#EXTINF:4,\ns1.m4s\n";
  const auto merge = MergeHlsDeltaPlaylist(held, delta);
  ASSERT_TRUE(merge.ok()) << merge.status();
  ASSERT_EQ(merge->outcome, HlsDeltaMergeOutcome::kMerged);
  EXPECT_EQ(merge->text.find("ID=\"a\""), std::string::npos) << merge->text;
  EXPECT_NE(merge->text.find("ID=\"b\""), std::string::npos) << merge->text;
  EXPECT_EQ(std::count(merge->text.begin(), merge->text.end(), 'c'),
            std::count(delta.begin(), delta.end(), 'c'))
      << merge->text;
}

TEST(HlsDeltaMergeTest, VersionOneDeltaKeepsItsOwnDateRanges) {
  const std::string held =
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:0\n"
      "#EXT-X-DATERANGE:ID=\"a\",START-DATE=\"2026-01-01T00:00:00Z\"\n"
      "#EXTINF:4,\ns0.m4s\n#EXTINF:4,\ns1.m4s\n";
  const std::string delta =
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:0\n"
      "#EXT-X-DATERANGE:ID=\"a\",START-DATE=\"2026-01-01T00:00:00Z\"\n"
      "#EXT-X-SKIP:SKIPPED-SEGMENTS=1\n#EXTINF:4,\ns1.m4s\n";
  const auto merge = MergeHlsDeltaPlaylist(held, delta);
  ASSERT_TRUE(merge.ok()) << merge.status();
  ASSERT_NE(merge->text.find("ID=\"a\""), std::string::npos) << merge->text;
  EXPECT_EQ(merge->text.find("ID=\"a\""), merge->text.rfind("ID=\"a\""));
}

std::string_view Query(std::string_view uri) {
  const std::size_t question = uri.find('?');
  return question == std::string_view::npos ? std::string_view()
                                            : uri.substr(question + 1);
}

constexpr std::string_view kBlockAndSkip =
    "CAN-BLOCK-RELOAD=YES,CAN-SKIP-UNTIL=24.0,PART-HOLD-BACK=3.0";

TEST(HlsDeliveryStateTest, FirstRequestIsPlain) {
  HlsDeliveryState state;
  const HlsReloadRequest request = state.NextRequest(kBase, At(0));
  EXPECT_EQ(request.uri, kBase);
  EXPECT_FALSE(request.blocking);
  EXPECT_FALSE(request.delta);
  EXPECT_FALSE(request.timeout.has_value());
}

TEST(HlsDeliveryStateTest, BlockingRequestNamesTheNextPart) {
  HlsDeliveryState state({.blocking_reload = true,
                          .delta_updates = false,
                          .blocking_reload_timeout_factor = 4.0});
  ASSERT_TRUE(state.OnPlaylist(Playlist(10, 3, 2, kBlockAndSkip), At(0)).ok());
  const HlsReloadRequest request = state.NextRequest(kBase, At(0.1));
  EXPECT_TRUE(request.blocking);
  EXPECT_FALSE(request.delta);
  EXPECT_EQ(Query(request.uri), "_HLS_msn=13&_HLS_part=2");
  EXPECT_EQ(request.timeout, absl::Seconds(16));
}

TEST(HlsDeliveryStateTest,
     BlockingRequestAsksForPartZeroAfterACompleteSegment) {
  HlsDeliveryState state({.blocking_reload = true,
                          .delta_updates = false,
                          .blocking_reload_timeout_factor = 2.5});
  ASSERT_TRUE(state.OnPlaylist(Playlist(10, 3, 0, kBlockAndSkip), At(0)).ok());
  const HlsReloadRequest request = state.NextRequest(kBase, At(0.1));
  EXPECT_EQ(Query(request.uri), "_HLS_msn=13&_HLS_part=0");
  EXPECT_EQ(request.timeout, absl::Seconds(10));
}

TEST(HlsDeliveryStateTest, BlockingRequestOmitsThePartWithoutPartInformation) {
  HlsDeliveryState state;
  ASSERT_TRUE(state
                  .OnPlaylist("#EXTM3U\n#EXT-X-TARGETDURATION:6\n"
                              "#EXT-X-SERVER-CONTROL:CAN-BLOCK-RELOAD=YES\n"
                              "#EXT-X-MEDIA-SEQUENCE:4\n" +
                                  Segment(4) + Segment(5),
                              At(0))
                  .ok());
  EXPECT_EQ(Query(state.NextRequest(kBase, At(1)).uri), "_HLS_msn=6");
}

TEST(HlsDeliveryStateTest, PollsWhenBlockingReloadIsNotAdvertisedOrDisabled) {
  HlsDeliveryState unadvertised;
  ASSERT_TRUE(
      unadvertised.OnPlaylist(Playlist(0, 3, 0, "CAN-SKIP-UNTIL=24.0"), At(0))
          .ok());
  EXPECT_FALSE(unadvertised.BlockingAdvertised());
  EXPECT_FALSE(unadvertised.NextRequest(kBase, At(40)).blocking);

  HlsDeliveryState disabled({.blocking_reload = false,
                             .delta_updates = false,
                             .blocking_reload_timeout_factor = 4.0});
  ASSERT_TRUE(
      disabled.OnPlaylist(Playlist(0, 3, 0, kBlockAndSkip), At(0)).ok());
  EXPECT_FALSE(disabled.BlockingAdvertised());
  EXPECT_EQ(disabled.NextRequest(kBase, At(1)).uri, kBase);
}

TEST(HlsDeliveryStateTest,
     ARenditionReportStartsTheFirstRequestWithDirectives) {
  HlsDeliveryState state;
  state.SeedFromRenditionReport(41, 3);
  const HlsReloadRequest request = state.NextRequest(kBase, At(0));
  EXPECT_TRUE(request.blocking);
  EXPECT_FALSE(request.delta);
  EXPECT_EQ(Query(request.uri), "_HLS_msn=41&_HLS_part=3");
  EXPECT_EQ(Query(state.NextRequest(kBase, At(1)).uri), "");
}

TEST(HlsDeliveryStateTest, ARenditionReportWithoutAPartNamesOnlyTheSequence) {
  HlsDeliveryState state;
  state.SeedFromRenditionReport(41, std::nullopt);
  EXPECT_EQ(Query(state.NextRequest(kBase, At(0)).uri), "_HLS_msn=41");
}

TEST(HlsDeliveryStateTest, ARenditionReportIsIgnoredOnceAPlaylistIsHeld) {
  HlsDeliveryState state;
  ASSERT_TRUE(state.OnPlaylist(Playlist(10, 3, 2, kBlockAndSkip), At(0)).ok());
  state.SeedFromRenditionReport(41, 3);
  EXPECT_EQ(Query(state.NextRequest(kBase, At(0.1)).uri),
            "_HLS_msn=13&_HLS_part=2&_HLS_skip=YES");
}

TEST(HlsDeliveryStateTest, ARenditionReportIsIgnoredWhenBlockingIsDisabled) {
  HlsDeliveryState state({.blocking_reload = false,
                          .delta_updates = true,
                          .blocking_reload_timeout_factor = 4.0});
  state.SeedFromRenditionReport(41, 3);
  EXPECT_EQ(state.NextRequest(kBase, At(0)).uri, kBase);
}

TEST(HlsDeliveryStateTest, ARenditionReportIsDroppedWhenBlockingIsNotAllowed) {
  HlsDeliveryState state;
  state.SeedFromRenditionReport(41, 3);
  EXPECT_EQ(state.NextRequest(kBase, At(0), false).uri, kBase);
  EXPECT_EQ(state.NextRequest(kBase, At(1)).uri, kBase);
}

TEST(HlsDeliveryStateTest, ANegativeRenditionReportIsRejected) {
  HlsDeliveryState state;
  state.SeedFromRenditionReport(-1, 0);
  state.SeedFromRenditionReport(5, -2);
  EXPECT_EQ(state.NextRequest(kBase, At(0)).uri, kBase);
}

TEST(HlsDeliveryStateTest, ARejectedSeededRequestResyncsWithoutDirectives) {
  HlsDeliveryState state;
  state.SeedFromRenditionReport(41, 3);
  ASSERT_TRUE(state.NextRequest(kBase, At(0)).blocking);
  EXPECT_EQ(state.OnHttpFailure(400).action, HlsReloadFailureAction::kResync);
  EXPECT_EQ(state.NextRequest(kBase, At(0)).uri, kBase);
}

TEST(HlsDeliveryStateTest, EndedPlaylistsAreNotReloadedWithDirectives) {
  HlsDeliveryState state;
  ASSERT_TRUE(
      state
          .OnPlaylist(Playlist(0, 3, 0, kBlockAndSkip) + "#EXT-X-ENDLIST\n",
                      At(0))
          .ok());
  EXPECT_EQ(state.NextRequest(kBase, At(1)).uri, kBase);
}

TEST(HlsDeliveryStateTest, AsksForADeltaOnlyWhileTheHeldPlaylistIsFresh) {
  HlsDeliveryState state;
  ASSERT_TRUE(state.OnPlaylist(Playlist(0, 8, 0, kBlockAndSkip), At(0)).ok());
  const HlsReloadRequest fresh = state.NextRequest(kBase, At(12));
  EXPECT_TRUE(fresh.delta);
  EXPECT_EQ(Query(fresh.uri), "_HLS_msn=8&_HLS_part=0&_HLS_skip=YES");
  const HlsReloadRequest stale = state.NextRequest(kBase, At(12.001));
  EXPECT_FALSE(stale.delta);
  EXPECT_EQ(Query(stale.uri), "_HLS_msn=8&_HLS_part=0");
}

TEST(HlsDeliveryStateTest, UsesVersionTwoWhenDateRangesCanBeSkipped) {
  HlsDeliveryState state;
  ASSERT_TRUE(state
                  .OnPlaylist(Playlist(0, 8, 0,
                                       "CAN-SKIP-UNTIL=24.0,"
                                       "CAN-SKIP-DATERANGES=YES"),
                              At(0))
                  .ok());
  EXPECT_EQ(Query(state.NextRequest(kBase, At(1)).uri), "_HLS_skip=v2");
}

TEST(HlsDeliveryStateTest, DoesNotAskForADeltaWhenDisabled) {
  HlsDeliveryState state({.blocking_reload = true,
                          .delta_updates = false,
                          .blocking_reload_timeout_factor = 4.0});
  ASSERT_TRUE(state.OnPlaylist(Playlist(0, 8, 0, kBlockAndSkip), At(0)).ok());
  EXPECT_FALSE(state.NextRequest(kBase, At(1)).delta);
}

TEST(HlsDeliveryStateTest, MergesADeltaIntoTheHeldPlaylist) {
  HlsDeliveryState state;
  const std::string first = Playlist(0, 8, 0, kBlockAndSkip);
  ASSERT_TRUE(state.OnPlaylist(first, At(0)).ok());
  ASSERT_TRUE(state.NextRequest(kBase, At(1)).delta);
  const std::string delta = LowLatencyHeader(0, kBlockAndSkip) +
                            "#EXT-X-SKIP:SKIPPED-SEGMENTS=6\n" + Segment(6) +
                            Segment(7) + Segment(8);
  const auto delivered = state.OnPlaylist(delta, At(2));
  ASSERT_TRUE(delivered.ok()) << delivered.status();
  EXPECT_EQ(delivered->kind, HlsPlaylistKind::kDeltaMerged);
  EXPECT_TRUE(delivered->progressed);
  EXPECT_EQ(delivered->text, Playlist(0, 9, 0, kBlockAndSkip));
  EXPECT_EQ(Query(state.NextRequest(kBase, At(2.5)).uri),
            "_HLS_msn=9&_HLS_part=0&_HLS_skip=YES");
}

TEST(HlsDeliveryStateTest, ReportsWhetherTheReplyChangedAnything) {
  HlsDeliveryState state;
  const std::string text = Playlist(0, 3, 1, kBlockAndSkip);
  const auto first = state.OnPlaylist(text, At(0));
  ASSERT_TRUE(first.ok());
  EXPECT_TRUE(first->progressed);
  ASSERT_FALSE(state.NextRequest(kBase, At(1)).uri.empty());
  const auto same = state.OnPlaylist(text, At(1));
  ASSERT_TRUE(same.ok());
  EXPECT_FALSE(same->progressed);
}

TEST(HlsDeliveryStateTest, MissingHistoryTriggersExactlyOneFullReload) {
  HlsDeliveryState state;
  ASSERT_TRUE(state.OnPlaylist(Playlist(10, 4, 0, kBlockAndSkip), At(0)).ok());
  ASSERT_TRUE(state.NextRequest(kBase, At(1)).delta);
  const std::string delta = LowLatencyHeader(2, kBlockAndSkip) +
                            "#EXT-X-SKIP:SKIPPED-SEGMENTS=6\n" + Segment(8);
  const auto delivered = state.OnPlaylist(delta, At(2));
  ASSERT_TRUE(delivered.ok()) << delivered.status();
  EXPECT_EQ(delivered->kind, HlsPlaylistKind::kReloadInFull);

  const HlsReloadRequest full = state.NextRequest(kBase, At(2));
  EXPECT_EQ(full.uri, kBase);
  EXPECT_FALSE(full.blocking);
  EXPECT_FALSE(full.delta);

  const auto recovered =
      state.OnPlaylist(Playlist(2, 7, 0, kBlockAndSkip), At(2.1));
  ASSERT_TRUE(recovered.ok());
  EXPECT_EQ(recovered->kind, HlsPlaylistKind::kFull);
  const HlsReloadRequest next = state.NextRequest(kBase, At(2.2));
  EXPECT_TRUE(next.blocking);
  EXPECT_TRUE(next.delta);
}

TEST(HlsDeliveryStateTest, RejectsASkipThatWasNotRequested) {
  HlsDeliveryState state;
  const std::string delta = LowLatencyHeader(0, "CAN-BLOCK-RELOAD=YES") +
                            "#EXT-X-SKIP:SKIPPED-SEGMENTS=2\n" + Segment(2);
  EXPECT_FALSE(state.OnPlaylist(delta, At(0)).ok());

  ASSERT_TRUE(
      state.OnPlaylist(Playlist(0, 4, 0, "CAN-BLOCK-RELOAD=YES"), At(1)).ok());
  ASSERT_FALSE(state.NextRequest(kBase, At(2)).delta);
  EXPECT_FALSE(state.OnPlaylist(delta, At(2)).ok());
}

TEST(HlsDeliveryStateTest, BadRequestResyncsWithAPlainReload) {
  HlsDeliveryState state;
  ASSERT_TRUE(state.OnPlaylist(Playlist(0, 4, 2, kBlockAndSkip), At(0)).ok());
  ASSERT_TRUE(state.NextRequest(kBase, At(1)).blocking);
  const HlsReloadFailure failure = state.OnHttpFailure(400);
  EXPECT_EQ(failure.action, HlsReloadFailureAction::kResync);
  EXPECT_EQ(state.NextRequest(kBase, At(1)).uri, kBase);
  ASSERT_TRUE(state.OnPlaylist(Playlist(0, 5, 0, kBlockAndSkip), At(1)).ok());
  EXPECT_TRUE(state.NextRequest(kBase, At(1.1)).blocking);
}

TEST(HlsDeliveryStateTest, BadRequestOnAPlainReloadIsAnOrdinaryFailure) {
  HlsDeliveryState state;
  ASSERT_FALSE(state.NextRequest(kBase, At(0)).blocking);
  EXPECT_EQ(state.OnHttpFailure(400).action, HlsReloadFailureAction::kNone);
}

TEST(HlsDeliveryStateTest, UnavailableAfterBlockingBacksOffAndCaps) {
  HlsDeliveryState state;
  ASSERT_TRUE(state.OnPlaylist(Playlist(0, 4, 0, kBlockAndSkip), At(0)).ok());
  std::vector<absl::Duration> delays;
  for (int attempt = 0; attempt < 6; ++attempt) {
    ASSERT_TRUE(state.NextRequest(kBase, At(1 + attempt)).blocking);
    const HlsReloadFailure failure = state.OnHttpFailure(503);
    EXPECT_EQ(failure.action, HlsReloadFailureAction::kRetryWithBackoff);
    delays.push_back(failure.delay);
  }
  EXPECT_EQ(delays,
            (std::vector<absl::Duration>{
                absl::Milliseconds(500), absl::Seconds(1), absl::Seconds(2),
                absl::Seconds(4), absl::Seconds(4), absl::Seconds(4)}));
  ASSERT_TRUE(state.NextRequest(kBase, At(10)).blocking);
  ASSERT_TRUE(state.OnPlaylist(Playlist(0, 5, 0, kBlockAndSkip), At(10)).ok());
  ASSERT_TRUE(state.NextRequest(kBase, At(11)).blocking);
  EXPECT_EQ(state.OnHttpFailure(503).delay, absl::Milliseconds(500));
}

TEST(HlsDeliveryStateTest, OtherStatusesFollowTheOrdinaryFailurePath) {
  HlsDeliveryState state;
  ASSERT_TRUE(state.OnPlaylist(Playlist(0, 4, 0, kBlockAndSkip), At(0)).ok());
  for (const int status : {404, 429, 500, 502}) {
    ASSERT_TRUE(state.NextRequest(kBase, At(1)).blocking);
    EXPECT_EQ(state.OnHttpFailure(status).action, HlsReloadFailureAction::kNone)
        << status;
  }
}

TEST(HlsDeliveryStateTest, BlockingTimeoutFallsBackToAPlainReload) {
  HlsDeliveryState state;
  ASSERT_TRUE(state.OnPlaylist(Playlist(0, 4, 0, kBlockAndSkip), At(0)).ok());
  ASSERT_TRUE(state.NextRequest(kBase, At(1)).blocking);
  EXPECT_EQ(state.OnBlockingTimeout().action, HlsReloadFailureAction::kResync);
  EXPECT_EQ(state.NextRequest(kBase, At(2)).uri, kBase);
}

TEST(HlsDeliveryStateTest, RequestsNeverCarryStaleDirectives) {
  HlsDeliveryState state;
  ASSERT_TRUE(state.OnPlaylist(Playlist(0, 4, 1, kBlockAndSkip), At(0)).ok());
  const HlsReloadRequest request = state.NextRequest(
      "https://cdn.example/m.m3u8?_HLS_msn=3&_HLS_part=1&k=v", At(1));
  EXPECT_EQ(
      request.uri,
      "https://cdn.example/m.m3u8?k=v&_HLS_msn=4&_HLS_part=1&_HLS_skip=YES");
}

}
}
