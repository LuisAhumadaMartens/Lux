#include <absl/status/status.h>
#include <absl/status/statusor.h>

#include <algorithm>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <optional>
#include <ostream>
#include <sstream>
#include <string>
#include <string_view>
#include <variant>

#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/codec/codec_string.h"
#include "umbra/manifest/dash_mpd_parser.h"
#include "umbra/manifest/presentation.h"
#include "umbra/manifest/segment.h"
#include "umbra/manifest/segment_index.h"

namespace umbra::manifest {
namespace {

struct PublishedMpd {
  std::string_view entry;
  std::string_view url;
};

void PrintTo(const PublishedMpd& mpd, std::ostream* stream) {
  *stream << mpd.entry;
}

std::string ReadPublished(std::string_view name) {
  std::ifstream file(std::string(LUX_MANIFEST_FIXTURE_DIR) + "/published/" +
                     std::string(name));
  return {std::istreambuf_iterator<char>(file),
          std::istreambuf_iterator<char>()};
}

std::string DurationText(penumbra::TimeDelta duration) {
  return duration.is_finite() ? std::to_string(duration.InMicroseconds())
                              : "unknown";
}

std::string Resolved(std::string_view manifest_url,
                     const DashTrackExtension& extension,
                     std::string_view reference) {
  absl::StatusOr<std::string> base = std::string(manifest_url);
  if (!extension.base_urls.empty()) {
    base = ResolveSegmentReference(manifest_url, extension.base_urls.front());
  }
  if (base.ok()) {
    base = ResolveSegmentReference(*base, reference);
  }
  return base.ok() ? *base : base.status().ToString();
}

void AppendSegment(std::ostream& out, std::string_view manifest_url,
                   const DashTrackExtension& extension,
                   const Segment& segment) {
  out << "segment=" << segment.sequence_number
      << " start_us=" << segment.start.InMicroseconds()
      << " duration_us=" << DurationText(segment.duration)
      << " url=" << Resolved(manifest_url, extension, segment.uri) << '\n';
}

void AppendAddressing(std::ostream& out, std::string_view manifest_url,
                      const DashTrackExtension& extension,
                      const SegmentIndex& index) {
  const auto* templated = dynamic_cast<const TemplateSegmentIndex*>(&index);
  if (templated == nullptr) {
    out << "addressing=explicit listed=" << index.size() << '\n';
    return;
  }
  out << "addressing="
      << (templated->UsesTimeOnly() ? "time-template" : "number-template")
      << " time_base=" << templated->TimeBase().numerator() << '/'
      << templated->TimeBase().denominator() << " listed=" << index.size()
      << '\n';
  for (const InitSection& init : index.InitSections()) {
    out << "init=" << Resolved(manifest_url, extension, init.uri) << '\n';
  }
  if (templated->OpenSeries().has_value()) {
    out << "open first=" << templated->OpenSeries()->first_sequence_number
        << " duration_ticks=" << templated->OpenSeries()->duration_ticks
        << '\n';
    const auto window = templated->WithOpenWindow(0, 2);
    if (!window.ok()) {
      out << window.status() << '\n';
      return;
    }
    for (std::size_t position = 0; position < (*window)->size(); ++position) {
      AppendSegment(out, manifest_url, extension, (*window)->At(position));
    }
    return;
  }
  if (!index.empty()) {
    AppendSegment(out, manifest_url, extension, index.At(0));
    AppendSegment(out, manifest_url, extension, index.At(index.size() - 1));
  }
}

std::string RangeText(const std::optional<ByteRange>& range) {
  return range.has_value()
             ? std::to_string(range->offset) + "-" +
                   std::to_string(range->offset + range->length - 1)
             : "none";
}

void AppendIndexLocation(std::ostream& out, std::string_view manifest_url,
                         const DashTrackExtension& extension,
                         const IndexLocation& location) {
  out << "addressing="
      << (location.source == IndexLocation::Source::kDashSegmentIndexBox
              ? "segment-base-index"
              : "segment-base-unlocated")
      << " period_start_us=" << location.period_start.InMicroseconds()
      << " time_base=1/" << location.timescale
      << " time_offset=" << location.presentation_time_offset << '\n';
  if (location.init_section.has_value()) {
    out << "init="
        << Resolved(manifest_url, extension, location.init_section->uri)
        << " bytes=" << RangeText(location.init_section->byte_range) << '\n';
  }
  out << "index=" << Resolved(manifest_url, extension, location.uri)
      << " bytes=" << RangeText(location.byte_range)
      << " exact=" << (location.index_range_exact ? "true" : "false") << '\n';
}

void AppendTrack(std::ostream& out, std::string_view manifest_url,
                 const Track& track) {
  out << "track id=" << track.id.Value() << " codecs=";
  std::string_view separator;
  for (const codec::CodecDescription& description : track.codecs) {
    out << separator << codec::FormatCodecString(description);
    separator = ",";
  }
  out << " bandwidth=" << track.bandwidth_bps.value_or(0);
  if (const auto* video = std::get_if<VideoTrackFormat>(&track.format)) {
    out << " width=" << video->width << " height=" << video->height;
    if (video->frame_rate.has_value()) {
      out << " frame_rate=" << video->frame_rate->numerator() << '/'
          << video->frame_rate->denominator();
    }
  } else if (const auto* audio = std::get_if<AudioTrackFormat>(&track.format)) {
    out << " sample_rate=" << audio->sample_rate
        << " channels=" << audio->channels.channel_count;
  }
  out << '\n';
  const auto* extension = std::get_if<DashTrackExtension>(&track.extension);
  const SegmentIndex* index = track.segments.Index();
  const std::optional<IndexLocation>& location = track.segments.Location();
  if (extension != nullptr && index != nullptr) {
    AppendAddressing(out, manifest_url, *extension, *index);
  } else if (extension != nullptr && location.has_value()) {
    AppendIndexLocation(out, manifest_url, *extension, *location);
  } else {
    out << "addressing=missing\n";
  }
}

std::string Model(std::string_view manifest_url,
                  const Presentation& presentation) {
  std::ostringstream out;
  out << "presentation type="
      << (presentation.type == PresentationType::kDynamic ? "dynamic"
                                                          : "static")
      << " duration_us=" << DurationText(presentation.duration) << '\n';
  for (const auto& period : presentation.periods) {
    out << "period id=" << period->id.Value()
        << " start_us=" << period->start.InMicroseconds()
        << " duration_us=" << DurationText(period->duration) << '\n';
    for (const auto& set : period->switching_sets) {
      out << "set id=" << set->id.Value() << " type="
          << (set->type == penumbra::StreamType::kAudio ? "audio" : "video")
          << " language=" << set->language << " roles="
          << (std::ranges::count(set->roles, Role::kMain) == 1 &&
                      set->roles.size() == 1
                  ? "main"
                  : "unexpected")
          << '\n';
      for (const auto& track : set->tracks) {
        AppendTrack(out, manifest_url, *track);
      }
    }
  }
  return out.str();
}

class PublishedDashMpdTest : public ::testing::TestWithParam<PublishedMpd> {};

TEST_P(PublishedDashMpdTest, MatchesTheExpectedPresentationModel) {
  const std::string name(GetParam().entry);
  const std::string xml = ReadPublished(name + ".mpd");
  ASSERT_FALSE(xml.empty());
  const std::string expected = ReadPublished(name + ".golden");
  ASSERT_FALSE(expected.empty());
  const absl::StatusOr<Presentation> parsed = ParseDashMpd(xml, GetParam().url);
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  EXPECT_EQ(Model(GetParam().url, *parsed), expected);
}

INSTANTIATE_TEST_SUITE_P(
    Livesim2, PublishedDashMpdTest,
    ::testing::Values(
        PublishedMpd{
            .entry = "dashif-livesim2-testpic-2s-vod",
            .url = "https://livesim.dashif.org/vod/testpic_2s/Manifest.mpd"},
        PublishedMpd{
            .entry = "dashif-livesim2-segtimeline-1-testpic-2s-live",
            .url = "https://livesim2.dashif.org/livesim2/segtimeline_1/"
                   "testpic_2s/Manifest.mpd"},
        PublishedMpd{
            .entry = "dashif-livesim2-testpic-2s-multi-period-live",
            .url = "https://livesim.dashif.org/livesim2/periods_60/testpic_2s/"
                   "Manifest.mpd"}));

INSTANTIATE_TEST_SUITE_P(
    LuxAuthored, PublishedDashMpdTest,
    ::testing::Values(PublishedMpd{
        .entry = "dashif-testvector-segmentbase-stand-in",
        .url = "https://media.example/segmentbase/manifest.mpd"}));

}
}
