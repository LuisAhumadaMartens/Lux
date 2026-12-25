#include "umbra/pipeline/dash_index_resolver.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/shared_bytes.h"
#include "umbra/demux/ebml.h"
#include "umbra/demux/mkv_elements.h"
#include "umbra/demux/mp4_box.h"
#include "umbra/demux/mp4_fragment.h"
#include "umbra/fetch/fetch_types.h"
#include "umbra/manifest/segment.h"
#include "umbra/manifest/segment_index.h"

namespace umbra::pipeline {
namespace {

constexpr std::uint64_t kMaxOffset =
    static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
constexpr std::uint64_t kMaxMicros =
    static_cast<std::uint64_t>(penumbra::internal::kMaxFiniteMicros);

struct ScaledTime {
  std::int64_t micros;
  std::uint64_t remainder;
};

std::optional<ScaledTime> ToMicros(std::uint64_t ticks,
                                   std::uint32_t timescale) {
  const std::uint64_t seconds = ticks / timescale;
  const std::uint64_t scaled_remainder = ticks % timescale * 1'000'000;
  const std::uint64_t fraction = scaled_remainder / timescale;
  if (seconds > (kMaxMicros - fraction) / 1'000'000) {
    return std::nullopt;
  }
  return ScaledTime{
      .micros = static_cast<std::int64_t>((seconds * 1'000'000) + fraction),
      .remainder = scaled_remainder % timescale};
}

std::optional<std::int64_t> PresentationMicros(
    std::uint64_t ticks, std::uint32_t timescale,
    const manifest::IndexLocation& location, const ScaledTime& offset) {
  const auto time = ToMicros(ticks, timescale);
  if (!time.has_value()) {
    return std::nullopt;
  }
  std::int64_t mapped = time->micros - offset.micros;
  if (time->remainder * location.timescale < offset.remainder * timescale) {
    --mapped;
  }
  if (__builtin_add_overflow(mapped, location.period_start.InMicroseconds(),
                             &mapped) ||
      mapped < penumbra::internal::kMinFiniteMicros ||
      mapped > penumbra::internal::kMaxFiniteMicros) {
    return std::nullopt;
  }
  return mapped;
}

absl::StatusOr<std::uint64_t> ValidateInput(
    const manifest::IndexLocation& location, const std::string& url,
    const penumbra::SharedBytes& bytes) {
  using Source = manifest::IndexLocation::Source;
  if (location.source != Source::kDashSegmentBase &&
      location.source != Source::kDashSegmentIndexBox) {
    return absl::UnimplementedError("index location is not DASH SegmentBase");
  }
  if (url.empty()) {
    return absl::InvalidArgumentError("index URL is empty");
  }
  if (!location.period_start.is_finite() || location.timescale == 0) {
    return absl::InvalidArgumentError("invalid DASH timeline mapping");
  }
  if ((location.source == Source::kDashSegmentIndexBox ||
       location.index_range_exact) &&
      !location.byte_range.has_value()) {
    return absl::InvalidArgumentError("DASH index range is missing");
  }
  std::uint64_t base = 0;
  if (location.byte_range.has_value()) {
    const auto& range = *location.byte_range;
    if (range.offset < 0 || range.length <= 0 ||
        range.offset >
            std::numeric_limits<std::int64_t>::max() - range.length ||
        std::cmp_not_equal(range.length, bytes.size())) {
      return absl::InvalidArgumentError("invalid or incomplete index range");
    }
    base = static_cast<std::uint64_t>(range.offset);
  }
  if (bytes.size() > kMaxOffset - base) {
    return absl::InvalidArgumentError("index response offset overflows");
  }
  return base;
}

struct LocatedSidx {
  demux::Sidx sidx;
  std::uint64_t box_end;
  std::optional<manifest::ByteRange> inferred_init;
};

bool StartsWithEbmlId(std::span<const std::uint8_t> bytes, std::uint32_t id) {
  if (bytes.size() < 4) {
    return false;
  }
  const std::uint32_t first = (static_cast<std::uint32_t>(bytes[0]) << 24U) |
                              (static_cast<std::uint32_t>(bytes[1]) << 16U) |
                              (static_cast<std::uint32_t>(bytes[2]) << 8U) |
                              static_cast<std::uint32_t>(bytes[3]);
  return first == id;
}

absl::StatusOr<demux::Sidx> ParseSidxBox(
    std::span<const std::uint8_t> remaining, const demux::BoxHeader& header) {
  const auto payload = remaining.subspan(
      header.header_size,
      static_cast<std::size_t>(header.total_size) - header.header_size);
  if (payload.empty() || payload[0] > 1) {
    return absl::UnimplementedError("unsupported sidx version");
  }
  return demux::ParseSidx(payload);
}

absl::StatusOr<LocatedSidx> FindSidx(const manifest::IndexLocation& location,
                                     const penumbra::SharedBytes& bytes,
                                     std::uint64_t base) {
  std::span<const std::uint8_t> remaining = bytes.span();
  std::optional<LocatedSidx> result;
  bool prefix_ftyp = false;
  std::optional<manifest::ByteRange> prefix_init;
  while (!remaining.empty()) {
    const auto header = demux::ParseBoxHeader(remaining);
    if (!header.ok()) {
      return header.status();
    }
    const std::uint64_t total = header->total_size;
    if (total == 0 || total > remaining.size()) {
      return absl::DataLossError("incomplete or unbounded index box");
    }
    if (location.index_range_exact &&
        (header->type != demux::kBoxSidx || total != remaining.size())) {
      return absl::DataLossError("exact index range is not one sidx box");
    }
    const std::uint64_t position = base + bytes.size() - remaining.size();
    if (position == 0 && header->type == demux::kBoxFtyp) {
      prefix_ftyp = true;
    } else if (prefix_ftyp && !prefix_init.has_value() &&
               header->type == demux::kBoxMoov) {
      prefix_init = manifest::ByteRange{
          .offset = 0, .length = static_cast<std::int64_t>(position + total)};
      prefix_ftyp = false;
    } else {
      prefix_ftyp = false;
    }
    if (header->type == demux::kBoxSidx) {
      if (result.has_value()) {
        return absl::UnimplementedError("multiple sidx boxes are unsupported");
      }
      auto parsed = ParseSidxBox(remaining, *header);
      if (!parsed.ok()) {
        return parsed.status();
      }
      result = LocatedSidx{.sidx = std::move(*parsed),
                           .box_end = position + total,
                           .inferred_init = prefix_init};
    }
    remaining = remaining.subspan(static_cast<std::size_t>(total));
  }
  if (!result.has_value()) {
    return absl::DataLossError("no sidx box in index response");
  }
  return std::move(*result);
}

using ExplicitParameters = manifest::ExplicitSegmentIndexParameters;

absl::Status AppendSegment(ExplicitParameters& parameters,
                           const std::string& url, std::int64_t start,
                           std::int64_t end, std::uint64_t offset,
                           std::uint64_t length) {
  std::int64_t duration = 0;
  if (end <= start || __builtin_sub_overflow(end, start, &duration) ||
      duration > penumbra::internal::kMaxFiniteMicros) {
    return absl::DataLossError("segment duration is unrepresentable");
  }
  manifest::Segment segment;
  segment.sequence_number =
      1 + static_cast<std::int64_t>(parameters.segments.size());
  segment.start = penumbra::MediaTime::FromMicroseconds(start);
  segment.duration = penumbra::TimeDelta::FromMicroseconds(duration);
  segment.uri = url;
  segment.byte_range =
      manifest::ByteRange{.offset = static_cast<std::int64_t>(offset),
                          .length = static_cast<std::int64_t>(length)};
  if (!parameters.init_sections.empty()) {
    segment.init_index = 0;
  }
  parameters.segments.push_back(std::move(segment));
  return absl::OkStatus();
}

absl::StatusOr<std::shared_ptr<const manifest::SegmentIndex>> CreateIndex(
    ExplicitParameters parameters) {
  auto index = manifest::ExplicitSegmentIndex::Create(std::move(parameters));
  if (!index.ok()) {
    return index.status();
  }
  return std::shared_ptr<const manifest::SegmentIndex>(std::move(*index));
}

const std::string& MediaReference(const manifest::IndexLocation& location,
                                  const std::string& url) {
  return location.uri == manifest::kBaseUrlReference ? location.uri : url;
}

bool SameResource(const std::string& url, const std::string& first,
                  const std::string& second) {
  if (first == second) {
    return true;
  }
  const auto resolved_first = manifest::ResolveSegmentReference(url, first);
  const auto resolved_second = manifest::ResolveSegmentReference(url, second);
  return resolved_first.ok() && resolved_second.ok() &&
         *resolved_first == *resolved_second;
}

absl::StatusOr<std::shared_ptr<const manifest::SegmentIndex>> BuildSidxIndex(
    const manifest::IndexLocation& location, const std::string& url,
    const LocatedSidx& located) {
  const demux::Sidx& sidx = located.sidx;
  if (sidx.timescale == 0 || sidx.references.empty()) {
    return absl::DataLossError("sidx has no timescale or references");
  }
  if (sidx.first_offset > kMaxOffset - located.box_end) {
    return absl::DataLossError("sidx first offset overflows");
  }
  std::uint64_t offset = located.box_end + sidx.first_offset;
  std::uint64_t ticks = sidx.earliest_presentation_time;
  const auto presentation_offset =
      ToMicros(location.presentation_time_offset, location.timescale);
  if (!presentation_offset.has_value()) {
    return absl::DataLossError("DASH presentation offset overflows");
  }
  auto start =
      PresentationMicros(ticks, sidx.timescale, location, *presentation_offset);
  if (!start.has_value()) {
    return absl::DataLossError("sidx presentation time overflows");
  }
  ExplicitParameters parameters;
  parameters.first_sequence_number = 1;
  if (location.init_section.has_value()) {
    parameters.init_sections.push_back(*location.init_section);
  } else if (located.inferred_init.has_value()) {
    parameters.init_sections.push_back(
        manifest::InitSection{.uri = MediaReference(location, url),
                              .byte_range = located.inferred_init,
                              .key_index = std::nullopt});
  }
  parameters.segments.reserve(sidx.references.size());
  for (const auto& reference : sidx.references) {
    if (reference.hierarchical) {
      return absl::UnimplementedError("hierarchical sidx is unsupported");
    }
    if (reference.size == 0 || reference.duration == 0 ||
        reference.size > kMaxOffset - offset ||
        reference.duration >
            std::numeric_limits<std::uint64_t>::max() - ticks) {
      return absl::DataLossError("invalid sidx reference");
    }
    ticks += reference.duration;
    auto end = PresentationMicros(ticks, sidx.timescale, location,
                                  *presentation_offset);
    if (!end.has_value()) {
      return absl::DataLossError("sidx duration is unrepresentable");
    }
    if (absl::Status status =
            AppendSegment(parameters, MediaReference(location, url), *start,
                          *end, offset, reference.size);
        !status.ok()) {
      return status;
    }
    offset += reference.size;
    start = end;
  }
  return CreateIndex(std::move(parameters));
}

struct WebmSegment {
  std::uint64_t data_offset;
  std::optional<std::uint64_t> end;
  demux::MkvInfo info;
};

absl::StatusOr<demux::EbmlHeader> ParseBoundedHeader(
    std::span<const std::uint8_t> bytes, std::size_t position) {
  if (position >= bytes.size()) {
    return absl::DataLossError("truncated WebM element");
  }
  return demux::ParseEbmlHeader(bytes.subspan(position));
}

bool FitsAfter(std::span<const std::uint8_t> bytes, std::size_t position,
               const demux::EbmlHeader& header) {
  return !header.UnknownSize() &&
         header.header_size <= bytes.size() - position &&
         header.size <= bytes.size() - position - header.header_size;
}

absl::StatusOr<WebmSegment> ParseWebmSegment(
    std::span<const std::uint8_t> init) {
  const auto ebml = ParseBoundedHeader(init, 0);
  if (!ebml.ok()) {
    return ebml.status();
  }
  if (ebml->id != demux::kIdEbml || !FitsAfter(init, 0, *ebml)) {
    return absl::DataLossError("WebM initialisation has no EBML header");
  }
  std::size_t position =
      ebml->header_size + static_cast<std::size_t>(ebml->size);
  const auto segment = ParseBoundedHeader(init, position);
  if (!segment.ok()) {
    return segment.status();
  }
  if (segment->id != demux::kIdSegment) {
    return absl::DataLossError("WebM initialisation has no Segment");
  }
  position += segment->header_size;
  WebmSegment result{
      .data_offset = position, .end = std::nullopt, .info = demux::MkvInfo()};
  if (!segment->UnknownSize()) {
    if (segment->size > kMaxOffset - position) {
      return absl::DataLossError("WebM Segment size overflows");
    }
    result.end = position + segment->size;
  }
  while (position < init.size()) {
    const auto child = ParseBoundedHeader(init, position);
    if (!child.ok()) {
      return child.status();
    }
    if (!FitsAfter(init, position, *child)) {
      break;
    }
    const auto size = static_cast<std::size_t>(child->size);
    if (child->id == demux::kIdInfo) {
      auto info =
          demux::ParseInfo(init.subspan(position + child->header_size, size));
      if (!info.ok()) {
        return info.status();
      }
      result.info = *info;
      return result;
    }
    position += child->header_size + size;
  }
  return absl::DataLossError("WebM initialisation has no Info element");
}

absl::StatusOr<std::vector<demux::MkvCuePoint>> ParseCuesElement(
    const manifest::IndexLocation& location,
    std::span<const std::uint8_t> bytes) {
  const auto header = ParseBoundedHeader(bytes, 0);
  if (!header.ok()) {
    return header.status();
  }
  if (!FitsAfter(bytes, 0, *header)) {
    return absl::DataLossError("incomplete or unbounded Cues element");
  }
  const auto size = static_cast<std::size_t>(header->size);
  if (location.index_range_exact &&
      header->header_size + size != bytes.size()) {
    return absl::DataLossError("exact index range is not one Cues element");
  }
  return demux::ParseCues(bytes.subspan(header->header_size, size));
}

struct WebmAccessPoint {
  std::uint64_t ticks;
  std::uint64_t offset;
};

absl::StatusOr<std::vector<WebmAccessPoint>> ClusterAccessPoints(
    const std::vector<demux::MkvCuePoint>& cues, std::uint64_t data_offset) {
  std::vector<WebmAccessPoint> points;
  points.reserve(cues.size());
  for (const demux::MkvCuePoint& cue : cues) {
    if (cue.cluster_position > kMaxOffset - data_offset) {
      return absl::DataLossError("WebM cue position overflows");
    }
    const WebmAccessPoint point{.ticks = cue.time,
                                .offset = data_offset + cue.cluster_position};
    if (!points.empty()) {
      const WebmAccessPoint& previous = points.back();
      if (point.offset < previous.offset || point.ticks < previous.ticks) {
        return absl::DataLossError("WebM cues are out of order");
      }
      if (point.offset == previous.offset || point.ticks == previous.ticks) {
        continue;
      }
    }
    points.push_back(point);
  }
  if (points.empty()) {
    return absl::DataLossError("WebM index has no cue points");
  }
  return points;
}

std::optional<std::uint64_t> LastClusterEnd(const WebmSegment& segment,
                                            std::uint64_t cues_offset,
                                            std::uint64_t last_cluster) {
  if (cues_offset <= last_cluster) {
    return segment.end;
  }
  return std::min(cues_offset, segment.end.value_or(cues_offset));
}

std::optional<std::int64_t> WebmMicros(std::uint64_t nanoseconds,
                                       const manifest::IndexLocation& location,
                                       const ScaledTime& offset) {
  constexpr std::uint32_t kNanosecondsPerSecond = 1'000'000'000;
  return PresentationMicros(nanoseconds, kNanosecondsPerSecond, location,
                            offset);
}

absl::StatusOr<std::uint64_t> WebmDurationNanoseconds(
    const demux::MkvInfo& info) {
  if (!info.duration_ticks.has_value()) {
    return absl::DataLossError("WebM initialisation has no Duration");
  }
  const double nanoseconds =
      *info.duration_ticks * static_cast<double>(info.timestamp_scale);
  if (!(nanoseconds < static_cast<double>(kMaxOffset))) {
    return absl::DataLossError("WebM Duration overflows");
  }
  return static_cast<std::uint64_t>(nanoseconds);
}

absl::StatusOr<std::shared_ptr<const manifest::SegmentIndex>> BuildWebmIndex(
    const manifest::IndexLocation& location, const std::string& url,
    std::span<const std::uint8_t> bytes, std::uint64_t cues_offset,
    std::span<const std::uint8_t> init) {
  const auto& init_section = location.init_section;
  if (!location.byte_range.has_value() || !init_section.has_value() ||
      !init_section->byte_range.has_value() ||
      init_section->byte_range->offset != 0 ||
      !SameResource(url, init_section->uri, location.uri)) {
    return absl::UnimplementedError(
        "a WebM index needs an index range and an initialisation range at the "
        "start of the media file");
  }
  if (std::cmp_not_equal(init_section->byte_range->length, init.size())) {
    return absl::DataLossError("incomplete WebM initialisation");
  }
  const auto segment = ParseWebmSegment(init);
  if (!segment.ok()) {
    return segment.status();
  }
  const auto cues = ParseCuesElement(location, bytes);
  if (!cues.ok()) {
    return cues.status();
  }
  const auto points = ClusterAccessPoints(*cues, segment->data_offset);
  if (!points.ok()) {
    return points.status();
  }
  const auto last_end =
      LastClusterEnd(*segment, cues_offset, points->back().offset);
  if (!last_end.has_value()) {
    return absl::UnimplementedError(
        "a WebM file of unknown size needs its Cues after the clusters");
  }
  if (*last_end <= points->back().offset) {
    return absl::DataLossError("WebM cue points past the end of the Segment");
  }
  const auto presentation_offset =
      ToMicros(location.presentation_time_offset, location.timescale);
  if (!presentation_offset.has_value()) {
    return absl::DataLossError("DASH presentation offset overflows");
  }
  const auto duration = WebmDurationNanoseconds(segment->info);
  if (!duration.ok()) {
    return duration.status();
  }
  const std::uint64_t scale = segment->info.timestamp_scale;
  std::vector<std::int64_t> times;
  times.reserve(points->size() + 1);
  for (const WebmAccessPoint& point : *points) {
    std::uint64_t nanoseconds = 0;
    if (__builtin_mul_overflow(point.ticks, scale, &nanoseconds)) {
      return absl::DataLossError("WebM cue time overflows");
    }
    const auto time = WebmMicros(nanoseconds, location, *presentation_offset);
    if (!time.has_value()) {
      return absl::DataLossError("WebM cue time overflows");
    }
    times.push_back(*time);
  }
  const auto end_time = WebmMicros(*duration, location, *presentation_offset);
  if (!end_time.has_value()) {
    return absl::DataLossError("WebM Duration overflows");
  }
  times.push_back(*end_time);
  ExplicitParameters parameters;
  parameters.first_sequence_number = 1;
  parameters.init_sections.push_back(*init_section);
  parameters.segments.reserve(points->size());
  for (std::size_t index = 0; index < points->size(); ++index) {
    const std::uint64_t offset = (*points)[index].offset;
    const std::uint64_t end =
        index + 1 < points->size() ? (*points)[index + 1].offset : *last_end;
    if (absl::Status status =
            AppendSegment(parameters, MediaReference(location, url),
                          times[index], times[index + 1], offset, end - offset);
        !status.ok()) {
      return status;
    }
  }
  return CreateIndex(std::move(parameters));
}

class DashIndexResolver final : public fetch::IndexResolver {
 public:
  [[nodiscard]] bool NeedsInitSection(
      const penumbra::SharedBytes& bytes) const override {
    return StartsWithEbmlId(bytes.span(), demux::kIdCues);
  }

  absl::StatusOr<std::shared_ptr<const manifest::SegmentIndex>> ParseIndex(
      const manifest::IndexLocation& location, const std::string& url,
      const penumbra::SharedBytes& bytes,
      const penumbra::SharedBytes& init_bytes) override {
    const auto base = ValidateInput(location, url, bytes);
    if (!base.ok()) {
      return base.status();
    }
    if (StartsWithEbmlId(bytes.span(), demux::kIdCues)) {
      return BuildWebmIndex(location, url, bytes.span(), *base,
                            init_bytes.span());
    }
    if (StartsWithEbmlId(bytes.span(), demux::kIdEbml)) {
      return absl::UnimplementedError(
          "a WebM file without an index range is not supported");
    }
    const auto sidx = FindSidx(location, bytes, *base);
    if (!sidx.ok()) {
      return sidx.status();
    }
    return BuildSidxIndex(location, url, *sidx);
  }
};

}

std::shared_ptr<fetch::IndexResolver> CreateDashIndexResolver() {
  return std::make_shared<DashIndexResolver>();
}

}
