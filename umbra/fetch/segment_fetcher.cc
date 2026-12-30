#include "umbra/fetch/segment_fetcher.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "absl/time/time.h"
#include "penumbra/interface/crypto_provider.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/abr/bandwidth_estimator.h"
#include "umbra/abr/link_meter.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/sequence_checker.h"
#include "umbra/base/status.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/tick_clock.h"
#include "umbra/base/time_ticks.h"
#include "umbra/base/url_redactor.h"
#include "umbra/fetch/fetch_failure.h"
#include "umbra/fetch/fetch_types.h"
#include "umbra/fetch/init_cache.h"
#include "umbra/manifest/ids.h"
#include "umbra/manifest/presentation.h"
#include "umbra/manifest/segment.h"
#include "umbra/manifest/segment_index.h"
#include "umbra/observability/log.h"
#include "umbra/observability/trace.h"
#include "umbra/source/cmcd.h"
#include "umbra/source/cmsd.h"
#include "umbra/source/url.h"

namespace umbra::fetch {

absl::Status ValidateFetchConfig(const FetchConfig& config) {
  if (config.max_concurrent_requests < 1 ||
      config.max_concurrent_requests > 16) {
    return absl::InvalidArgumentError(
        "max_concurrent_requests must be between 1 and 16");
  }
  if (config.max_concurrent_requests_per_host < 1 ||
      config.max_concurrent_requests_per_host > 8) {
    return absl::InvalidArgumentError(
        "max_concurrent_requests_per_host must be between 1 and 8");
  }
  if (config.max_manifest_requests < 1 || config.max_init_requests < 1 ||
      config.max_media_requests < 1 ||
      config.max_media_requests_per_stream < 1 ||
      config.max_prefetch_requests < 1 ||
      config.max_queued_segments_per_stream < 1) {
    return absl::InvalidArgumentError("every request cap must be positive");
  }
  if (config.init_cache_max_entries < 1 ||
      config.init_cache_max_entries > 256) {
    return absl::InvalidArgumentError(
        "init_cache_max_entries must be between 1 and 256");
  }
  if (config.connect_timeout <= absl::ZeroDuration()) {
    return absl::InvalidArgumentError("connect_timeout must be positive");
  }
  if (config.read_timeout <= absl::ZeroDuration()) {
    return absl::InvalidArgumentError("read_timeout must be positive");
  }
  if (config.chunk_min_burst_bytes == 0) {
    return absl::InvalidArgumentError("chunk_min_burst_bytes must be positive");
  }
  if (config.chunk_burst_gap <= absl::ZeroDuration() ||
      config.chunk_burst_gap == absl::InfiniteDuration()) {
    return absl::InvalidArgumentError("chunk_burst_gap must be finite");
  }
  if (config.cmcd.has_value()) {
    if (config.cmcd->session_id.empty() ||
        (config.cmcd->format != CmcdFormat::kDash &&
         config.cmcd->format != CmcdFormat::kHls)) {
      return absl::InvalidArgumentError("invalid CMCD configuration");
    }
    source::CmcdData data;
    data.session_id = config.cmcd->session_id;
    if (!config.cmcd->content_id.empty()) {
      data.content_id = config.cmcd->content_id;
    }
    auto headers = source::SerializeCmcdHeaders(data);
    if (!headers.ok()) {
      return headers.status();
    }
  }
  return absl::OkStatus();
}

namespace {

using penumbra::MediaTime;
using penumbra::RequestClass;

constexpr size_t Slot(StreamKind kind) { return static_cast<size_t>(kind); }
constexpr size_t kMaxCachedKeys = 64;
constexpr size_t kMaxRecordedChunks = 4096;

constexpr std::array<StreamKind, kStreamKindCount> kAllKinds = {
    StreamKind::kVideo, StreamKind::kAudio};

enum class ItemKind : uint8_t { kIndex, kKey, kInit, kMedia };
enum class ItemState : uint8_t { kQueued, kInFlight, kDone };

struct PartRef {
  uint64_t parent = 0;
  manifest::Segment descriptor;
  uint64_t hint = 0;
  std::optional<std::int64_t> open_range_from;
};

struct HeldIndex {
  std::string url;
  penumbra::SharedBytes bytes;
};

struct Item {
  ItemKind kind = ItemKind::kMedia;
  ItemState state = ItemState::kQueued;
  manifest::TrackId track;
  manifest::Segment segment;
  manifest::InitSection init;
  std::string key_uri;
  std::string key_cache_key;
  std::string required_key_uri;
  std::string required_key_cache_key;
  std::optional<manifest::KeyReference> key_reference;
  std::int64_t sequence_number = 0;
  manifest::IndexLocation location;
  std::string url;
  std::string cache_key;
  std::optional<manifest::ByteRange> combined_init_range;
  std::optional<manifest::ByteRange> range;
  std::string index_base_url;
  std::optional<HeldIndex> held_index;
  uint64_t estimated_bytes = 0;
  uint64_t request_id = 0;
  bool from_cache = false;
  bool prefetch = false;
  penumbra::SharedBytes bytes;
  bool streamed = false;
  bool end_pending = false;
  uint64_t emitted_bytes = 0;
  uint64_t emit_generation = 0;
  std::vector<penumbra::SharedBytes> held_chunks;
  std::optional<PartRef> part;
};

struct HintState {
  uint64_t id = 0;
  std::string uri;
  std::int64_t start = 0;
  std::optional<std::int64_t> length;
  std::optional<std::int64_t> received_end;
  bool confirmed = false;
};

struct PartCursor {
  uint64_t parent = 0;
  std::int64_t sequence_number = 0;
  MediaTime parent_start;
  size_t next_part = 0;
  manifest::Segment descriptor;
  std::optional<HintState> hint;
};

struct ParentDelivery {
  uint64_t parent = 0;
  uint64_t generation = 0;
  manifest::TrackId track;
  manifest::Segment descriptor;
  uint64_t emitted_bytes = 0;
};

struct ParentView {
  manifest::Segment segment;
  bool open = false;
  std::optional<manifest::HlsPreloadHint> hint;
};

struct Stream {
  bool selected = false;
  StreamSelection selection;
  std::string media_base_url;
  manifest::SegmentIndexProvider provider;
  uint64_t generation = 0;
  MediaTime frontier;
  MediaTime delivered_until;
  std::deque<Item> queue;
  std::optional<std::string> last_init_key;
  std::optional<std::pair<std::string, penumbra::SharedBytes>> combined_init;
  std::optional<StreamSuccessor> successor;
  std::string prefetched_init_key;
  absl::Status error;
  bool end_reported = false;
  bool waiting = false;
  bool awaiting_decision = false;
  std::optional<StreamRestart> restart;
  std::optional<PartCursor> cursor;
  std::optional<ParentDelivery> parent;
  std::optional<std::pair<std::string, std::int64_t>> refused_hint;
};

struct Request {
  StreamKind kind = StreamKind::kVideo;
  RequestClass request_class = RequestClass::kMedia;
  std::string host;
  std::string url;
  std::string wire_url;
  std::string response_url;
  std::string injected_cmcd;
  std::string key_uri;
  std::unique_ptr<penumbra::HttpRequestHandle> handle;
  std::optional<uint64_t> expected_length;
  bool expect_partial = false;
  std::vector<penumbra::SharedBytes> parts;
  absl::Duration last_arrival = absl::ZeroDuration();
  bool link_measured = false;
  bool metered = false;
  std::vector<abr::internal::ChunkArrival> chunk_arrivals;
  bool chunk_arrivals_complete = true;
  bool idle_gap_seen = false;
  std::unique_ptr<penumbra::Aes128CbcDecryptor> decryptor;
  std::vector<std::uint8_t> plaintext;
  bool decrypting = false;
  bool stream_media = false;
  uint64_t bytes = 0;
  std::optional<std::int64_t> cmsd_estimated_throughput_kbps;
  std::optional<std::int64_t> cmsd_max_bitrate_kbps;
  std::optional<int> http_status;
  base::TimeTicks idle_deadline;
};

struct CachedKey {
  penumbra::SharedBytes bytes;
};

struct KeyTarget {
  std::string uri;
  std::string cache_key;
};

bool IsSampleEncryption(manifest::KeyMethod method) {
  return method == manifest::KeyMethod::kSampleAes ||
         method == manifest::KeyMethod::kSampleAesCtr;
}

bool ValidRange(const manifest::ByteRange& range) {
  return range.offset >= 0 && range.length > 0 &&
         range.offset <=
             std::numeric_limits<std::int64_t>::max() - range.length;
}

std::optional<manifest::ByteRange> CombineRanges(
    const manifest::ByteRange& first, const manifest::ByteRange& second) {
  if (!ValidRange(first) || !ValidRange(second)) {
    return std::nullopt;
  }
  const auto first_end = first.offset + first.length;
  const auto second_end = second.offset + second.length;
  const auto gap = std::max(
      {std::int64_t{0}, second.offset - first_end, first.offset - second_end});
  constexpr std::int64_t kMaxGapBytes = 65'536;
  if (gap > kMaxGapBytes || static_cast<std::uint64_t>(gap) >
                                static_cast<std::uint64_t>(first.length) +
                                    static_cast<std::uint64_t>(second.length)) {
    return std::nullopt;
  }
  const auto start = std::min(first.offset, second.offset);
  return manifest::ByteRange{.offset = start,
                             .length = std::max(first_end, second_end) - start};
}

std::optional<penumbra::SharedBytes> SliceRange(
    const penumbra::SharedBytes& bytes, const manifest::ByteRange& outer,
    const manifest::ByteRange& inner) {
  if (!ValidRange(outer) || !ValidRange(inner) || inner.offset < outer.offset ||
      inner.offset + inner.length > outer.offset + outer.length ||
      !std::in_range<size_t>(inner.offset - outer.offset) ||
      !std::in_range<size_t>(inner.length)) {
    return std::nullopt;
  }
  return bytes.Slice(static_cast<size_t>(inner.offset - outer.offset),
                     static_cast<size_t>(inner.length));
}

std::vector<std::uint8_t> SequenceIv(std::int64_t sequence_number) {
  std::vector<std::uint8_t> iv(16, 0);
  auto value = static_cast<std::uint64_t>(sequence_number);
  for (size_t index = 0; index < 8; ++index) {
    iv[15 - index] = static_cast<std::uint8_t>(value & 0xffU);
    value >>= 8;
  }
  return iv;
}

std::string KeyCacheKey(const std::string& uri,
                        const manifest::KeyReference& reference) {
  constexpr std::array<char, 16> kHex = {'0', '1', '2', '3', '4', '5',
                                         '6', '7', '8', '9', 'a', 'b',
                                         'c', 'd', 'e', 'f'};
  std::string result = uri;
  result.push_back('|');
  result += std::to_string(static_cast<int>(reference.method));
  result.push_back('|');
  result += reference.key_format;
  result.push_back('|');
  for (const std::uint8_t byte : reference.iv) {
    result.push_back(kHex.at(byte >> 4));
    result.push_back(kHex.at(byte & 0x0f));
  }
  return result;
}

absl::Status MediaCorruptStatus() {
  const base::UrlRedactor redactor;
  return base::MakeError(base::ErrorCode::kMediaCorrupt, redactor);
}

constexpr int ClassRank(RequestClass request_class) {
  switch (request_class) {
    case RequestClass::kManifest:
    case RequestClass::kLicence:
      return 0;
    case RequestClass::kInit:
      return 1;
    case RequestClass::kMedia:
      return 2;
    case RequestClass::kPrefetch:
      return 3;
  }
  return 3;
}

std::string HostOf(const std::string& url) {
  const size_t scheme_end = url.find("://");
  const size_t start = scheme_end == std::string::npos ? 0 : scheme_end + 3;
  size_t end = url.find_first_of("/?#", start);
  if (end == std::string::npos) {
    end = url.size();
  }
  std::string authority = url.substr(start, end - start);
  const size_t at = authority.rfind('@');
  if (at != std::string::npos) {
    authority.erase(0, at + 1);
  }
  return absl::AsciiStrToLower(authority);
}

bool IsHttpsUrl(const std::string& url) {
  return absl::AsciiStrToLower(url).starts_with("https://");
}

bool IsHttpUrl(const std::string& url) {
  return absl::AsciiStrToLower(url).starts_with("http://");
}

absl::StatusOr<std::string> ResolveUrl(const std::string& base,
                                       const std::string& reference) {
  if (base.empty()) {
    auto parsed = source::UrlReference::ParseAbsolute(reference);
    if (!parsed.ok()) {
      return parsed.status();
    }
    return parsed->ToString();
  }
  return manifest::ResolveSegmentReference(base, reference);
}

std::optional<std::int64_t> CmcdDuration(penumbra::TimeDelta duration) {
  if (!duration.is_finite() || duration.InMicroseconds() < 0) {
    return std::nullopt;
  }
  const auto micros = duration.InMicroseconds();
  const auto millis = (micros / 1000) + (micros % 1000 >= 500 ? 1 : 0);
  if (millis > source::kCmcdMaxInteger) {
    return std::nullopt;
  }
  return millis;
}

std::optional<std::int64_t> CmcdBitrate(std::optional<std::int64_t> bandwidth) {
  if (!bandwidth.has_value() || *bandwidth < 0) {
    return std::nullopt;
  }
  const auto bitrate = (*bandwidth / 1000) + (*bandwidth % 1000 >= 500 ? 1 : 0);
  return bitrate <= source::kCmcdMaxInteger ? std::make_optional(bitrate)
                                            : std::nullopt;
}

std::optional<std::int64_t> RepresentableCmcdInteger(
    std::optional<std::int64_t> value) {
  constexpr std::int64_t kRoundingHeadroom = 50;
  if (!value.has_value() || *value < 0 ||
      *value > source::kCmcdMaxInteger - kRoundingHeadroom) {
    return std::nullopt;
  }
  return value;
}

bool SameResolvedUrl(const std::string& first_base,
                     const std::string& second_base,
                     const std::string& reference) {
  const auto first = ResolveUrl(first_base, reference);
  const auto second = ResolveUrl(second_base, reference);
  return first.ok() && second.ok() && *first == *second;
}

absl::Status AddCmcd(penumbra::HttpRequest& request, const CmcdConfig& config,
                     StreamKind kind, const Item& item,
                     std::optional<std::int64_t> bandwidth, bool dynamic,
                     std::string& injected_cmcd) {
  source::CmcdData data;
  data.session_id = config.session_id;
  if (!config.content_id.empty()) {
    data.content_id = config.content_id;
  }
  CmcdPlaybackState state;
  if (config.playback_state) {
    state = config.playback_state(kind);
  }
  data.startup = state.startup;
  data.buffer_starvation = state.buffer_starvation;
  data.playback_rate_milli = state.playback_rate_milli;
  data.streaming_format = config.format == CmcdFormat::kDash
                              ? source::CmcdStreamingFormat::kDash
                              : source::CmcdStreamingFormat::kHls;
  data.stream_type =
      dynamic ? source::CmcdStreamType::kLive : source::CmcdStreamType::kVod;
  if (item.kind == ItemKind::kIndex) {
    data.object_type = config.format == CmcdFormat::kHls
                           ? source::CmcdObjectType::kManifest
                           : source::CmcdObjectType::kOther;
  } else if (item.kind == ItemKind::kKey) {
    data.object_type = source::CmcdObjectType::kKey;
  } else if (item.kind == ItemKind::kInit) {
    data.object_type = source::CmcdObjectType::kInitialization;
  } else {
    if (kind == StreamKind::kAudio) {
      data.object_type = source::CmcdObjectType::kAudio;
    } else if (config.format == CmcdFormat::kDash) {
      data.object_type = source::CmcdObjectType::kVideo;
    }
    data.bitrate_kbps = CmcdBitrate(bandwidth);
    data.duration_ms = CmcdDuration(item.segment.duration);
    data.buffer_length_ms = RepresentableCmcdInteger(state.buffer_length_ms);
    data.measured_throughput_kbps =
        RepresentableCmcdInteger(state.measured_throughput_kbps);
    data.top_bitrate_kbps = RepresentableCmcdInteger(state.top_bitrate_kbps);
    data.deadline_ms = RepresentableCmcdInteger(state.deadline_ms);
  }
  if (config.query) {
    auto query = source::SerializeCmcdQuery(data);
    if (!query.ok()) {
      return query.status();
    }
    auto status = source::AddCmcdQuery(request.url, *query);
    if (status.ok()) {
      injected_cmcd = std::move(*query);
    }
    return status;
  }
  auto headers = source::SerializeCmcdHeaders(data);
  if (!headers.ok()) {
    return headers.status();
  }
  for (auto& [name, value] : *headers) {
    request.headers.push_back(
        {.name = std::move(name), .value = std::move(value)});
  }
  return absl::OkStatus();
}

absl::Status MaybeAddCmcd(penumbra::HttpRequest& request,
                          const std::optional<CmcdConfig>& config,
                          StreamKind kind, const Item& item,
                          std::optional<std::int64_t> bandwidth, bool dynamic,
                          std::string& injected_cmcd) {
  if (!config.has_value()) {
    return absl::OkStatus();
  }
  if (item.kind == ItemKind::kIndex) {
    const auto index_source = item.location.source;
    const bool hls =
        config->format == CmcdFormat::kHls &&
        index_source == manifest::IndexLocation::Source::kHlsMediaPlaylist;
    const bool dash =
        config->format == CmcdFormat::kDash &&
        (index_source == manifest::IndexLocation::Source::kDashSegmentBase ||
         index_source == manifest::IndexLocation::Source::kDashSegmentIndexBox);
    if (!hls && !dash) {
      return absl::OkStatus();
    }
  }
  return AddCmcd(request, *config, kind, item, bandwidth, dynamic,
                 injected_cmcd);
}

absl::StatusOr<std::string> HlsIndexBaseUrl(
    const Request& request, const Item& item,
    const penumbra::HttpMetrics& metrics) {
  std::string final_url =
      !request.response_url.empty() ? request.response_url : metrics.final_url;
  if (final_url.empty() || final_url == request.wire_url) {
    final_url = item.url;
  } else if (!request.injected_cmcd.empty()) {
    auto logical_url = source::RemoveInjectedCmcdQuery(std::move(final_url),
                                                       request.injected_cmcd);
    if (!logical_url.ok()) {
      return logical_url.status();
    }
    final_url = std::move(*logical_url);
  }
  auto validated_url = ResolveUrl("", final_url);
  if (!validated_url.ok()) {
    return validated_url.status();
  }
  if (IsHttpsUrl(item.url) && IsHttpUrl(*validated_url)) {
    return absl::PermissionDeniedError(
        "the HLS playlist redirect downgraded HTTPS");
  }
  return *std::move(validated_url);
}

bool IsMediaSegment(RequestClass request_class) {
  return request_class == RequestClass::kMedia ||
         request_class == RequestClass::kPrefetch;
}

absl::Status HttpStatusError(int status, RequestClass request_class) {
  const std::string message = absl::StrCat("HTTP status ", status);
  if (status == 401 || status == 403) {
    return absl::PermissionDeniedError(message);
  }
  if (status == 404 || status == 410) {
    return absl::NotFoundError(message);
  }
  if (status == 408 || status == 504) {
    return absl::DeadlineExceededError(message);
  }
  if (status == 429 || status >= 500 ||
      (status == 425 && IsMediaSegment(request_class))) {
    return absl::UnavailableError(message);
  }
  return absl::InvalidArgumentError(message);
}

std::optional<size_t> LocateNext(const manifest::SegmentIndex& index,
                                 MediaTime time) {
  if (index.empty()) {
    return std::nullopt;
  }
  if (time < index.Start()) {
    return 0;
  }
  if (const auto found = index.FindByTime(time)) {
    return found;
  }
  if (time >= index.End()) {
    return std::nullopt;
  }
  size_t low = 0;
  size_t high = index.size();
  while (low < high) {
    const size_t middle = low + ((high - low) / 2);
    if (index.StartOf(middle) < time) {
      low = middle + 1;
    } else {
      high = middle;
    }
  }
  if (low >= index.size()) {
    return std::nullopt;
  }
  return low;
}

MediaTime RestartStart(const manifest::SegmentIndex& index,
                       const StreamRestart& restart) {
  const std::optional<size_t> first = LocateNext(index, restart.earliest);
  if (!first.has_value()) {
    return restart.earliest;
  }
  size_t chosen = *first;
  if (restart.alignment == RestartAlignment::kFirstSegmentAtOrAfterEarliest &&
      index.StartOf(chosen) < restart.earliest && chosen + 1 < index.size()) {
    ++chosen;
  }
  if (const std::optional<size_t> last = LocateNext(index, restart.latest);
      last.has_value() && chosen > *last) {
    chosen = *last;
  }
  return index.StartOf(chosen);
}

uint64_t EstimateBytes(const manifest::Track& track,
                       const manifest::Segment& segment) {
  if (segment.byte_range.has_value() && segment.byte_range->length > 0) {
    return static_cast<uint64_t>(segment.byte_range->length);
  }
  const int64_t bandwidth = track.bandwidth_bps.value_or(0);
  if (!segment.duration.is_finite() || bandwidth <= 0) {
    return 0;
  }
  const double seconds =
      static_cast<double>(segment.duration.InMicroseconds()) / 1e6;
  return static_cast<uint64_t>(static_cast<double>(bandwidth) * seconds / 8.0);
}

std::optional<ParentView> FindParent(const manifest::SegmentIndex& index,
                                     std::int64_t sequence_number) {
  if (const manifest::HlsOpenSegment* open = index.OpenSegment();
      open != nullptr && open->segment.sequence_number == sequence_number) {
    return ParentView{
        .segment = open->segment, .open = true, .hint = open->part_hint};
  }
  if (const auto position = index.FindBySequence(sequence_number)) {
    return ParentView{
        .segment = index.At(*position), .open = false, .hint = std::nullopt};
  }
  return std::nullopt;
}

MediaTime PartStart(const manifest::Segment& parent, size_t part) {
  MediaTime start = parent.start;
  for (size_t i = 0; i < part && i < parent.hls_parts.size(); ++i) {
    start = start + parent.hls_parts[i].duration;
  }
  return start;
}

size_t LatestIndependentPart(const manifest::Segment& parent, MediaTime time) {
  size_t chosen = 0;
  MediaTime start = parent.start;
  for (size_t i = 0; i < parent.hls_parts.size(); ++i) {
    if (start > time) {
      break;
    }
    if (parent.hls_parts[i].independent && !parent.hls_parts[i].gap) {
      chosen = i;
    }
    start = start + parent.hls_parts[i].duration;
  }
  return chosen;
}

bool HintCovers(const HintState& hint, const manifest::HlsPart& part) {
  if (hint.uri != part.uri) {
    return false;
  }
  if (hint.length.has_value()) {
    return !hint.confirmed && part.byte_range.has_value() &&
           part.byte_range->offset == hint.start &&
           part.byte_range->length == *hint.length;
  }
  if (!part.byte_range.has_value()) {
    return !hint.confirmed && hint.start == 0;
  }
  if (part.byte_range->offset < hint.start ||
      (!hint.confirmed && part.byte_range->offset != hint.start)) {
    return false;
  }
  return !hint.received_end.has_value() ||
         part.byte_range->offset + part.byte_range->length <=
             *hint.received_end;
}

bool SameHint(const HintState& state, const manifest::HlsPreloadHint& hint) {
  return state.uri == hint.uri &&
         state.start == hint.byte_range_start.value_or(0) &&
         state.length == hint.byte_range_length;
}

manifest::Segment PartUnit(const manifest::Segment& parent, MediaTime start) {
  manifest::Segment unit;
  unit.sequence_number = parent.sequence_number;
  unit.start = start;
  unit.duration = penumbra::TimeDelta::Zero();
  unit.init_index = parent.init_index;
  unit.key_index = parent.key_index;
  unit.discontinuity_sequence = parent.discontinuity_sequence;
  return unit;
}

void RecomputeFrontier(Stream& stream) {
  MediaTime frontier = stream.delivered_until;
  for (const Item& item : stream.queue) {
    if (item.kind == ItemKind::kMedia) {
      frontier = std::max(frontier, item.segment.End());
    }
  }
  stream.frontier = frontier;
}

bool BelongsToOpenParent(const Stream& stream, const Item& item) {
  return stream.parent.has_value() && item.part.has_value() &&
         item.part->parent == stream.parent->parent;
}

bool HasEmittedMedia(const Stream& stream) {
  return stream.parent.has_value() ||
         std::ranges::any_of(stream.queue, [](const Item& item) {
           return item.kind == ItemKind::kMedia && item.emitted_bytes > 0;
         });
}

penumbra::SharedBytes AssembleBody(Request& request) {
  if (request.parts.size() == 1) {
    return std::move(request.parts.front());
  }
  std::vector<uint8_t> joined;
  joined.reserve(request.bytes);
  for (const penumbra::SharedBytes& part : request.parts) {
    const std::span<const uint8_t> view = part.span();
    joined.insert(joined.end(), view.begin(), view.end());
  }
  return penumbra::SharedBytes::Adopt(std::move(joined));
}

RequestClass ClassFor(const Item& item, const LoadWindow& window) {
  switch (item.kind) {
    case ItemKind::kIndex:
    case ItemKind::kKey:
      return RequestClass::kManifest;
    case ItemKind::kInit:
      return RequestClass::kInit;
    case ItemKind::kMedia:
      break;
  }
  return item.segment.start < window.demand_until ? RequestClass::kMedia
                                                  : RequestClass::kPrefetch;
}

penumbra::RequestPriority PriorityFor(RequestClass request_class) {
  if (request_class == RequestClass::kPrefetch) {
    return penumbra::RequestPriority::kLow;
  }
  if (request_class == RequestClass::kMedia) {
    return penumbra::RequestPriority::kNormal;
  }
  return penumbra::RequestPriority::kHigh;
}

struct QueueTotals {
  int media_items = 0;
  uint64_t bytes = 0;
};

QueueTotals TotalsOf(const Stream& stream) {
  QueueTotals totals;
  for (const Item& queued : stream.queue) {
    if (queued.kind == ItemKind::kMedia) {
      ++totals.media_items;
      totals.bytes += queued.estimated_bytes;
    }
  }
  return totals;
}

bool FitsMediaByteBudget(uint64_t budget, uint64_t queued, uint64_t estimate) {
  return budget > 0 &&
         (queued == 0 || (queued <= budget && estimate <= budget - queued));
}

}

class SegmentFetcher::Impl : public std::enable_shared_from_this<Impl> {
 public:
  Impl(FetcherDependencies dependencies, const FetchConfig& config)
      : deps_(std::move(dependencies)),
        config_(config),
        cache_(config.init_cache_max_entries),
        link_meter_(config.link_min_sample_bytes) {}

  ~Impl() {
    for (auto& entry : requests_) {
      entry.second.handle->Cancel();
    }
  }

  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;

  absl::Status SelectTrack(StreamKind kind, StreamSelection selection,
                           SwitchMode mode);
  absl::Status UpdateTrack(StreamKind kind,
                           std::shared_ptr<const manifest::Track> track,
                           bool dynamic, std::optional<std::string> base_url,
                           std::optional<MediaTime> period_end,
                           bool period_closed);
  void ClearTrack(StreamKind kind);
  void SetSuccessor(StreamKind kind, std::optional<StreamSuccessor> successor);
  uint64_t Seek(MediaTime position);
  std::optional<uint64_t> RestartStream(StreamKind kind,
                                        const StreamRestart& restart);
  void OnBufferChanged();
  void SetMediaLoading(bool enabled);
  [[nodiscard]] bool AwaitsDemand(const Item& item) const {
    return !media_loading_ &&
           (item.kind == ItemKind::kInit || item.kind == ItemKind::kMedia ||
            item.held_index.has_value());
  }
  void Retry(StreamKind kind);
  void AddScheduleHold();
  void ReleaseScheduleHold();
  [[nodiscard]] LoaderState State(StreamKind kind) const;
  [[nodiscard]] std::optional<penumbra::TimeDelta> NextSegmentDuration(
      StreamKind kind) const;
  [[nodiscard]] size_t InFlightRequests() const { return requests_.size(); }
  [[nodiscard]] size_t InitCacheSize() const { return cache_.size(); }

  void HandleResponse(uint64_t id, const penumbra::HttpResponseHead& head);
  void HandleChunk(uint64_t id, penumbra::HttpChunk chunk);
  void RecordChunkArrival(Request& request,
                          const penumbra::HttpChunk& chunk) const;
  [[nodiscard]] bool MeasureAsBursts(
      const Request& request, const penumbra::HttpMetrics& metrics) const;
  void HandleComplete(uint64_t id, const penumbra::HttpMetrics& metrics);
  void HandleError(uint64_t id, absl::Status status);
  void ArmIdleTimer(uint64_t id, absl::Duration delay);
  void ExtendIdleDeadline(Request& request) const;
  void HandleIdleTimer(uint64_t id);

 private:
  class Callbacks;

  struct Candidate {
    int rank = 0;
    MediaTime start;
    size_t stream = 0;
    size_t item = 0;
    uint64_t generation = 0;
    RequestClass request_class = RequestClass::kMedia;
  };

  Stream& StreamOf(StreamKind kind) { return streams_.at(Slot(kind)); }
  [[nodiscard]] const Stream& StreamOf(StreamKind kind) const {
    return streams_.at(Slot(kind));
  }

  void Schedule();
  bool DeliverStream(StreamKind kind);
  absl::Status DeliverIndex(StreamKind kind, Stream& stream, Item& item);
  static absl::Status QueueIndexInit(Stream& stream, Item& index,
                                     const manifest::InitSection& section,
                                     std::string index_url);
  bool CheckEnd(StreamKind kind);
  bool PlanStream(StreamKind kind);
  bool PlanIndexFetch(StreamKind kind, Stream& stream);
  enum class PartStep : uint8_t { kNone, kProgress, kWait, kBlocked, kFailed };
  [[nodiscard]] bool PartsEnabled(StreamKind kind, const Stream& stream) const;
  static bool BeginParent(Stream& stream, const manifest::SegmentIndex& index,
                          uint64_t parent);
  PartStep PlanPart(StreamKind kind, Stream& stream,
                    const manifest::SegmentIndex& index,
                    const LoadWindow& window, const QueueTotals& totals);
  PartStep PlanSegment(StreamKind kind, Stream& stream,
                       const manifest::SegmentIndex& index,
                       const LoadWindow& window, const QueueTotals& totals);
  bool ReconcileHint(Stream& stream, PartCursor& cursor,
                     const ParentView& parent);
  void WithdrawHint(Stream& stream);
  void EndFinishedParent(StreamKind kind);
  void EmitPartChunk(StreamKind kind, Item& item, penumbra::SharedBytes bytes);
  bool DropFailedHint(uint64_t id, StreamKind kind);
  bool PlanMedia(StreamKind kind, Stream& stream,
                 const manifest::SegmentIndex& index);
  bool QueueSuccessorInit(Stream& stream);
  std::vector<Candidate> CollectCandidates() const;
  void DispatchAll();
  void DispatchItem(StreamKind kind, Item& item, RequestClass request_class);
  absl::Status StartItem(StreamKind kind, Item& item,
                         RequestClass request_class);
  const manifest::KeyReference* KeyReferenceFor(StreamKind kind,
                                                const Item& item);
  static std::vector<std::uint8_t> KeyIv(
      const manifest::KeyReference& reference, const Item& item);
  std::optional<SampleAesKey> SampleAesKeyFor(StreamKind kind,
                                              const Item& item);
  absl::Status PrepareDecryption(StreamKind kind, const Item& item,
                                 Request& tracked);
  [[nodiscard]] bool CanStart(RequestClass request_class,
                              const std::string& host) const;
  [[nodiscard]] int ClassCap(RequestClass request_class) const;
  void ReleaseRequest(uint64_t id, bool cancel);
  void CancelItem(Item& item);
  void CancelAll(Stream& stream);
  void Fail(StreamKind kind, absl::Status status);
  void FailRequest(uint64_t id, absl::Status status);
  Item* FindItem(StreamKind kind, uint64_t request_id);
  void EmitMediaChunk(StreamKind kind, Item& item, penumbra::SharedBytes bytes);
  void StreamMediaChunk(StreamKind kind, Item& item,
                        penumbra::SharedBytes bytes);
  void FlushHeldChunks(StreamKind kind);
  static void ResetStreamedState(Item& item);
  void FinishHeldSegment(StreamKind kind, Item& item);
  void DiscardForSwitch(Stream& stream, SwitchMode mode);
  void EndStreamedSegment(StreamKind kind, const Item& item);
  void RecordTransferSample(uint64_t id, StreamKind kind, Request& request,
                            const penumbra::HttpMetrics& metrics);
  void ReportResponseHints(StreamKind kind, const Request& request) const;
  [[nodiscard]] bool MediaSlotFree(StreamKind kind,
                                   RequestClass request_class) const;
  void HoldMediaSlotForDecision(StreamKind kind);
  absl::Status FinishBody(Request& request, Item& item);
  void CacheCompletedItem(const Item& item);
  absl::StatusOr<KeyTarget> QueueKey(Stream& stream,
                                     const manifest::SegmentIndex& index,
                                     std::optional<std::uint32_t> key_index,
                                     std::set<std::string>& queued_keys);
  absl::Status QueueMedia(Stream& stream, const manifest::SegmentIndex& index,
                          const manifest::Segment& segment, uint64_t estimate);

  FetcherDependencies deps_;
  FetchConfig config_;
  InitCache cache_;
  std::map<std::string, CachedKey> key_cache_;
  std::array<Stream, kStreamKindCount> streams_;
  std::map<uint64_t, Request> requests_;
  std::map<std::string, uint64_t> pending_key_requests_;
  std::map<std::string, int> host_counts_;
  std::array<int, 5> class_counts_{};
  abr::LinkMeter link_meter_;
  uint64_t next_request_id_ = 0;
  uint64_t next_parent_id_ = 0;
  uint64_t next_hint_id_ = 0;
  uint64_t generation_ = 0;
  MediaTime position_;
  bool scheduling_ = false;
  bool dirty_ = false;
  size_t schedule_holds_ = 0;
  bool media_loading_ = true;
  base::SequenceChecker sequence_;
};

class SegmentFetcher::Impl::Callbacks final
    : public penumbra::HttpTransportCallbacks {
 public:
  Callbacks(std::weak_ptr<Impl> impl,
            std::shared_ptr<base::SequencedTaskRunner> runner, uint64_t id)
      : impl_(std::move(impl)), runner_(std::move(runner)), id_(id) {}

  absl::Status OnResponse(penumbra::HttpResponseHead head) override {
    runner_->PostTask(
        [impl = impl_, id = id_, head = std::move(head)]() mutable {
          if (const std::shared_ptr<Impl> target = impl.lock()) {
            target->HandleResponse(id, head);
          }
        });
    return absl::OkStatus();
  }

  absl::Status OnChunk(penumbra::HttpChunk chunk) override {
    runner_->PostTask(
        [impl = impl_, id = id_, chunk = std::move(chunk)]() mutable {
          if (const std::shared_ptr<Impl> target = impl.lock()) {
            target->HandleChunk(id, std::move(chunk));
          }
        });
    return absl::OkStatus();
  }

  absl::Status OnComplete(penumbra::HttpMetrics metrics) override {
    runner_->PostTask(
        [impl = impl_, id = id_, metrics = std::move(metrics)]() mutable {
          if (const std::shared_ptr<Impl> target = impl.lock()) {
            target->HandleComplete(id, metrics);
          }
        });
    return absl::OkStatus();
  }

  absl::Status OnError(absl::Status error) override {
    runner_->PostTask(
        [impl = impl_, id = id_, error = std::move(error)]() mutable {
          if (const std::shared_ptr<Impl> target = impl.lock()) {
            target->HandleError(id, std::move(error));
          }
        });
    return absl::OkStatus();
  }

 private:
  std::weak_ptr<Impl> impl_;
  std::shared_ptr<base::SequencedTaskRunner> runner_;
  uint64_t id_;
};

void SegmentFetcher::Impl::DiscardForSwitch(Stream& stream, SwitchMode mode) {
  const bool cancel = mode == SwitchMode::kCancelInFlight;
  if (cancel && !HasEmittedMedia(stream)) {
    CancelAll(stream);
    stream.frontier = stream.delivered_until;
    return;
  }
  size_t committed = 0;
  for (size_t i = 0; i < stream.queue.size(); ++i) {
    const Item& queued = stream.queue.at(i);
    if (cancel ? queued.emitted_bytes > 0 || BelongsToOpenParent(stream, queued)
               : queued.kind != ItemKind::kIndex &&
                     queued.state != ItemState::kQueued) {
      committed = i + 1;
    }
  }
  std::deque<Item> kept;
  for (size_t i = 0; i < stream.queue.size(); ++i) {
    Item& queued = stream.queue.at(i);
    if (queued.kind == ItemKind::kIndex ||
        ((cancel || queued.state == ItemState::kQueued) && i >= committed)) {
      CancelItem(queued);
    } else {
      kept.push_back(std::move(queued));
    }
  }
  stream.queue = std::move(kept);
  stream.cursor.reset();
  RecomputeFrontier(stream);
}

absl::Status SegmentFetcher::Impl::SelectTrack(StreamKind kind,
                                               StreamSelection selection,
                                               SwitchMode mode) {
  assert(sequence_.CalledOnValidSequence());
  if (selection.track == nullptr) {
    return absl::InvalidArgumentError("a track is required");
  }
  const penumbra::StreamType expected = kind == StreamKind::kVideo
                                            ? penumbra::StreamType::kVideo
                                            : penumbra::StreamType::kAudio;
  if (selection.track->type() != expected) {
    return absl::InvalidArgumentError("the track does not match the stream");
  }
  Stream& stream = StreamOf(kind);
  const bool handover = stream.selected && selection.period_start.has_value();
  if (!handover && stream.selected &&
      stream.selection.track->id == selection.track->id) {
    return UpdateTrack(kind, std::move(selection.track), selection.dynamic,
                       std::move(selection.base_url), selection.period_end,
                       selection.period_closed);
  }
  if (handover) {
    CancelAll(stream);
    stream.frontier = *selection.period_start;
    stream.delivered_until = *selection.period_start;
  } else if (!stream.selected) {
    stream.selected = true;
    stream.delivered_until = position_;
    stream.frontier = position_;
    CancelAll(stream);
  } else {
    DiscardForSwitch(stream, mode);
  }
  stream.generation = ++generation_;
  stream.restart.reset();
  stream.selection = std::move(selection);
  stream.media_base_url = stream.selection.base_url;
  stream.provider = stream.selection.track->segments;
  stream.last_init_key.reset();
  stream.combined_init.reset();
  stream.successor.reset();
  stream.prefetched_init_key.clear();
  stream.error = absl::OkStatus();
  stream.end_reported = false;
  stream.waiting = false;
  Schedule();
  return absl::OkStatus();
}

absl::Status SegmentFetcher::Impl::UpdateTrack(
    StreamKind kind, std::shared_ptr<const manifest::Track> track, bool dynamic,
    std::optional<std::string> base_url, std::optional<MediaTime> period_end,
    bool period_closed) {
  assert(sequence_.CalledOnValidSequence());
  Stream& stream = StreamOf(kind);
  if (!stream.selected || track == nullptr ||
      track->id != stream.selection.track->id) {
    return absl::FailedPreconditionError("the track is not selected");
  }
  const auto& location = track->segments.Location();
  const bool base_changed =
      base_url.has_value() && location.has_value() &&
      (!SameResolvedUrl(stream.selection.base_url, *base_url, location->uri) ||
       (location->init_section.has_value() &&
        !SameResolvedUrl(stream.selection.base_url, *base_url,
                         location->init_section->uri)));
  stream.selection.track = std::move(track);
  stream.selection.dynamic = dynamic;
  stream.selection.period_end = period_end;
  stream.selection.period_closed = period_closed;
  if (base_url.has_value()) {
    stream.selection.base_url = std::move(*base_url);
  }
  const manifest::SegmentIndexProvider& incoming =
      stream.selection.track->segments;
  const bool deferred_location_changed =
      (incoming.Location().has_value() ||
       stream.provider.Location().has_value()) &&
      (incoming.Location() != stream.provider.Location() || base_changed);
  if (deferred_location_changed) {
    CancelAll(stream);
    stream.generation = ++generation_;
    stream.frontier = stream.delivered_until;
    stream.last_init_key.reset();
    stream.combined_init.reset();
    stream.waiting = false;
  } else if (incoming.is_resolved()) {
    for (auto it = stream.queue.begin(); it != stream.queue.end();) {
      if (it->kind == ItemKind::kIndex) {
        CancelItem(*it);
        it = stream.queue.erase(it);
      } else {
        ++it;
      }
    }
  }
  if (incoming.is_resolved() || !stream.provider.is_resolved() ||
      deferred_location_changed) {
    stream.provider = incoming;
    stream.waiting = false;
    stream.media_base_url = stream.selection.base_url;
  }
  stream.end_reported = false;
  Schedule();
  return absl::OkStatus();
}

void SegmentFetcher::Impl::ClearTrack(StreamKind kind) {
  assert(sequence_.CalledOnValidSequence());
  Stream& stream = StreamOf(kind);
  CancelAll(stream);
  stream = Stream();
  stream.generation = ++generation_;
}

void SegmentFetcher::Impl::SetSuccessor(
    StreamKind kind, std::optional<StreamSuccessor> successor) {
  assert(sequence_.CalledOnValidSequence());
  Stream& stream = StreamOf(kind);
  const bool same = stream.successor.has_value() == successor.has_value() &&
                    (!successor.has_value() ||
                     (stream.successor->track == successor->track &&
                      stream.successor->base_url == successor->base_url &&
                      stream.successor->start == successor->start));
  if (same) {
    return;
  }
  stream.successor = std::move(successor);
  stream.prefetched_init_key.clear();
  Schedule();
}

uint64_t SegmentFetcher::Impl::Seek(MediaTime position) {
  assert(sequence_.CalledOnValidSequence());
  position_ = position;
  ++generation_;
  for (const StreamKind kind : kAllKinds) {
    Stream& stream = StreamOf(kind);
    if (!stream.selected) {
      continue;
    }
    CancelAll(stream);
    stream.generation = generation_;
    stream.frontier = position;
    stream.delivered_until = position;
    stream.last_init_key.reset();
    stream.prefetched_init_key.clear();
    stream.error = absl::OkStatus();
    stream.end_reported = false;
    stream.waiting = false;
  }
  Schedule();
  return generation_;
}

std::optional<uint64_t> SegmentFetcher::Impl::RestartStream(
    StreamKind kind, const StreamRestart& restart) {
  assert(sequence_.CalledOnValidSequence());
  Stream& stream = StreamOf(kind);
  if (!stream.selected || !stream.error.ok() || !restart.earliest.is_finite() ||
      !restart.latest.is_finite() || restart.latest < restart.earliest) {
    return std::nullopt;
  }
  CancelAll(stream);
  stream.generation = ++generation_;
  stream.frontier = restart.earliest;
  stream.delivered_until = restart.earliest;
  stream.last_init_key.reset();
  stream.prefetched_init_key.clear();
  stream.end_reported = false;
  stream.waiting = false;
  stream.restart.reset();
  if (const manifest::SegmentIndex* index = stream.provider.Index();
      index != nullptr) {
    stream.frontier = RestartStart(*index, restart);
    stream.delivered_until = stream.frontier;
  } else {
    stream.restart = restart;
  }
  return stream.generation;
}

void SegmentFetcher::Impl::OnBufferChanged() {
  assert(sequence_.CalledOnValidSequence());
  Schedule();
}

void SegmentFetcher::Impl::SetMediaLoading(bool enabled) {
  assert(sequence_.CalledOnValidSequence());
  if (media_loading_ == enabled) {
    return;
  }
  media_loading_ = enabled;
  if (enabled) {
    Schedule();
  }
}

void SegmentFetcher::Impl::AddScheduleHold() {
  assert(sequence_.CalledOnValidSequence());
  ++schedule_holds_;
}

void SegmentFetcher::Impl::ReleaseScheduleHold() {
  assert(sequence_.CalledOnValidSequence());
  assert(schedule_holds_ != 0);
  if (--schedule_holds_ == 0) {
    Schedule();
  }
}

void SegmentFetcher::Impl::Retry(StreamKind kind) {
  assert(sequence_.CalledOnValidSequence());
  Stream& stream = StreamOf(kind);
  if (!stream.selected || stream.error.ok()) {
    return;
  }
  stream.error = absl::OkStatus();
  stream.frontier = stream.delivered_until;
  stream.last_init_key.reset();
  stream.cursor.reset();
  Schedule();
}

LoaderState SegmentFetcher::Impl::State(StreamKind kind) const {
  const Stream& stream = StreamOf(kind);
  if (!stream.error.ok()) {
    return LoaderState::kError;
  }
  if (!stream.selected) {
    return LoaderState::kIdle;
  }
  if (stream.queue.empty()) {
    return stream.waiting ? LoaderState::kWaitingForAvailability
                          : LoaderState::kIdle;
  }
  switch (stream.queue.front().kind) {
    case ItemKind::kIndex:
    case ItemKind::kKey:
      return LoaderState::kLoadingIndex;
    case ItemKind::kInit:
      return LoaderState::kLoadingInit;
    case ItemKind::kMedia:
      return LoaderState::kLoadingMedia;
  }
  return LoaderState::kIdle;
}

std::optional<penumbra::TimeDelta> SegmentFetcher::Impl::NextSegmentDuration(
    StreamKind kind) const {
  const Stream& stream = StreamOf(kind);
  if (!stream.selected || !stream.error.ok() || stream.end_reported) {
    return std::nullopt;
  }
  const auto queued = std::ranges::find_if(stream.queue, [](const Item& item) {
    return item.kind == ItemKind::kMedia && item.state == ItemState::kQueued;
  });
  if (queued != stream.queue.end()) {
    return queued->segment.duration;
  }
  const manifest::SegmentIndex* index = stream.provider.Index();
  if (index == nullptr) {
    return std::nullopt;
  }
  MediaTime frontier = stream.restart.has_value()
                           ? RestartStart(*index, *stream.restart)
                           : stream.frontier;
  for (;;) {
    const auto position = LocateNext(*index, frontier);
    if (!position.has_value()) {
      return std::nullopt;
    }
    const manifest::Segment segment = index->At(*position);
    if (segment.End() <= frontier) {
      return std::nullopt;
    }
    if (!segment.gap) {
      return segment.duration;
    }
    frontier = segment.End();
  }
}

void SegmentFetcher::Impl::Schedule() {
  if (scheduling_ || schedule_holds_ != 0) {
    dirty_ = true;
    return;
  }
  scheduling_ = true;
  bool again = true;
  while (again) {
    dirty_ = false;
    again = false;
    for (const StreamKind kind : kAllKinds) {
      again = DeliverStream(kind) || again;
      again = CheckEnd(kind) || again;
    }
    for (const StreamKind kind : kAllKinds) {
      again = PlanStream(kind) || again;
    }
    DispatchAll();
    again = dirty_ || again;
  }
  scheduling_ = false;
}

bool SegmentFetcher::Impl::DeliverStream(StreamKind kind) {
  LUX_TRACE(kNet, "deliver_stream");
  bool delivered = false;
  for (;;) {
    EndFinishedParent(kind);
    FlushHeldChunks(kind);
    Stream& stream = StreamOf(kind);
    if (stream.queue.empty() ||
        stream.queue.front().state != ItemState::kDone) {
      return delivered;
    }
    Item item = std::move(stream.queue.front());
    stream.queue.pop_front();
    delivered = true;
    const uint64_t generation = stream.generation;
    switch (item.kind) {
      case ItemKind::kIndex: {
        const absl::Status status = DeliverIndex(kind, stream, item);
        if (!status.ok()) {
          Fail(kind, status);
          return true;
        }
        break;
      }
      case ItemKind::kKey:
        break;
      case ItemKind::kInit: {
        if (item.prefetch) {
          break;
        }
        InitSegmentData data;
        data.kind = kind;
        data.track = item.track;
        data.generation = generation;
        data.section = std::move(item.init);
        data.bytes = std::move(item.bytes);
        data.from_cache = item.from_cache;
        deps_.sink->OnInitSegment(std::move(data));
        if (stream.generation == generation &&
            stream.combined_init.has_value() &&
            stream.combined_init->first == item.cache_key) {
          stream.combined_init.reset();
        }
        break;
      }
      case ItemKind::kMedia: {
        FinishHeldSegment(kind, item);
        stream.delivered_until =
            std::max(stream.delivered_until, item.segment.End());
        MediaSegmentData data;
        data.kind = kind;
        data.track = item.track;
        data.generation = generation;
        data.sample_aes = SampleAesKeyFor(kind, item);
        data.segment = std::move(item.segment);
        data.bytes = std::move(item.bytes);
        if (!item.streamed) {
          deps_.sink->OnMediaSegment(std::move(data));
        }
        break;
      }
    }
    if (StreamOf(kind).generation != generation) {
      return true;
    }
  }
}

absl::Status SegmentFetcher::Impl::DeliverIndex(StreamKind kind, Stream& stream,
                                                Item& item) {
  std::optional<penumbra::SharedBytes> init_bytes;
  std::string index_url =
      item.index_base_url.empty() ? item.url : item.index_base_url;
  if (item.held_index.has_value()) {
    init_bytes = std::move(item.bytes);
    item.bytes = std::move(item.held_index->bytes);
    index_url = std::move(item.held_index->url);
  } else if (item.combined_init_range.has_value()) {
    if (!item.range.has_value() || !item.location.byte_range.has_value()) {
      return absl::DataLossError("invalid combined index response");
    }
    auto index_bytes =
        SliceRange(item.bytes, *item.range, *item.location.byte_range);
    init_bytes = SliceRange(item.bytes, *item.range, *item.combined_init_range);
    if (!index_bytes.has_value() || !init_bytes.has_value()) {
      return absl::DataLossError("invalid combined index response");
    }
    item.bytes = std::move(*index_bytes);
  } else if (const auto& section = item.location.init_section;
             section.has_value() && section->byte_range.has_value() &&
             !section->key_index.has_value() &&
             deps_.resolver->NeedsInitSection(item.bytes)) {
    return QueueIndexInit(stream, item, *section, std::move(index_url));
  }
  auto parsed =
      deps_.resolver->ParseIndex(item.location, index_url, item.bytes,
                                 init_bytes.value_or(penumbra::SharedBytes()));
  if (!parsed.ok()) {
    return parsed.status();
  }
  if (!item.location.init_section.has_value() &&
      (*parsed)->InitSections().size() == 1) {
    const auto& init = (*parsed)->InitSections().front();
    const auto init_url = ResolveUrl(stream.selection.base_url, init.uri);
    if (init_url.ok() && *init_url == item.url && init.byte_range.has_value() &&
        !init.key_index.has_value() &&
        std::in_range<std::int64_t>(item.bytes.size())) {
      const auto response_range = item.range.value_or(manifest::ByteRange{
          .offset = 0, .length = static_cast<std::int64_t>(item.bytes.size())});
      init_bytes = SliceRange(item.bytes, response_range, *init.byte_range);
      if (init_bytes.has_value()) {
        item.cache_key = InitCacheKey(item.url, init.byte_range);
      }
    }
  }
  if (init_bytes.has_value()) {
    stream.combined_init.emplace(item.cache_key, *init_bytes);
    cache_.Insert(item.cache_key, std::move(*init_bytes));
  }
  stream.provider = stream.provider.WithIndex(*std::move(parsed));
  if (!item.index_base_url.empty()) {
    stream.media_base_url = item.index_base_url;
  }
  deps_.sink->OnIndexResolved(kind, stream.selection.track->id,
                              stream.provider);
  return absl::OkStatus();
}

absl::Status SegmentFetcher::Impl::QueueIndexInit(
    Stream& stream, Item& index, const manifest::InitSection& section,
    std::string index_url) {
  auto url = ResolveUrl(stream.selection.base_url, section.uri);
  if (!url.ok()) {
    return url.status();
  }
  Item item;
  item.kind = ItemKind::kIndex;
  item.track = index.track;
  item.url = *std::move(url);
  item.range = section.byte_range;
  item.cache_key = InitCacheKey(item.url, item.range);
  item.location = std::move(index.location);
  item.held_index =
      HeldIndex{.url = std::move(index_url), .bytes = std::move(index.bytes)};
  stream.queue.push_front(std::move(item));
  return absl::OkStatus();
}

bool SegmentFetcher::Impl::CheckEnd(StreamKind kind) {
  Stream& stream = StreamOf(kind);
  if (!stream.selected || !stream.error.ok() || stream.end_reported ||
      !stream.provider.is_resolved() || !stream.queue.empty()) {
    return false;
  }
  if (stream.selection.dynamic) {
    const bool reached_end = stream.selection.period_end.has_value() &&
                             stream.frontier >= *stream.selection.period_end;
    const bool exhausted_closed_period =
        stream.selection.period_closed &&
        !LocateNext(*stream.provider.Index(), stream.frontier).has_value();
    if (!reached_end && !exhausted_closed_period) {
      return false;
    }
  } else if (LocateNext(*stream.provider.Index(), stream.frontier)
                 .has_value()) {
    return false;
  }
  stream.end_reported = true;
  deps_.sink->OnEndOfStream(kind, stream.generation);
  return true;
}

bool SegmentFetcher::Impl::PlanStream(StreamKind kind) {
  Stream& stream = StreamOf(kind);
  if (!stream.selected || !stream.error.ok() || stream.end_reported) {
    return false;
  }
  const manifest::SegmentIndex* index = stream.provider.Index();
  if (index == nullptr) {
    return PlanIndexFetch(kind, stream);
  }
  return PlanMedia(kind, stream, *index);
}

bool SegmentFetcher::Impl::PlanIndexFetch(StreamKind kind, Stream& stream) {
  const auto& location = stream.provider.Location();
  if (deps_.resolver == nullptr || !location.has_value()) {
    if (location.has_value() && stream.selection.dynamic &&
        location->source ==
            manifest::IndexLocation::Source::kHlsMediaPlaylist) {
      stream.waiting = true;
      return false;
    }
    Fail(kind, absl::FailedPreconditionError(
                   "the segment index is deferred and cannot be resolved"));
    return true;
  }
  if (!stream.queue.empty()) {
    return false;
  }
  auto url = ResolveUrl(stream.selection.base_url, location->uri);
  if (!url.ok()) {
    Fail(kind, url.status());
    return true;
  }
  Item item;
  item.kind = ItemKind::kIndex;
  item.track = stream.selection.track->id;
  item.location = *location;
  item.url = *std::move(url);
  item.range = location->byte_range;
  if ((location->source == manifest::IndexLocation::Source::kDashSegmentBase ||
       location->source ==
           manifest::IndexLocation::Source::kDashSegmentIndexBox) &&
      location->byte_range.has_value() && location->init_section.has_value() &&
      location->init_section->byte_range.has_value() &&
      !location->init_section->key_index.has_value()) {
    auto init_url =
        ResolveUrl(stream.selection.base_url, location->init_section->uri);
    auto combined = CombineRanges(*location->byte_range,
                                  *location->init_section->byte_range);
    if (init_url.ok() && *init_url == item.url && combined.has_value()) {
      item.range = *combined;
      item.combined_init_range = *location->init_section->byte_range;
      item.cache_key = InitCacheKey(*init_url, item.combined_init_range);
    }
  }
  stream.queue.push_back(std::move(item));
  return true;
}

bool SegmentFetcher::Impl::PartsEnabled(StreamKind kind,
                                        const Stream& stream) const {
  return stream.selection.dynamic && stream.selection.track != nullptr &&
         deps_.sink->SupportsPartialSegments(kind, stream.selection.track->id);
}

bool SegmentFetcher::Impl::BeginParent(Stream& stream,
                                       const manifest::SegmentIndex& index,
                                       uint64_t parent) {
  manifest::Segment chosen;
  size_t first_part = 0;
  std::optional<manifest::HlsPreloadHint> hint;
  if (const auto position = LocateNext(index, stream.frontier)) {
    chosen = index.At(*position);
    if (chosen.End() <= stream.frontier || chosen.gap ||
        chosen.hls_parts.empty() || stream.frontier <= chosen.start) {
      return false;
    }
    first_part = LatestIndependentPart(chosen, stream.frontier);
    if (first_part == 0) {
      return false;
    }
  } else {
    const manifest::HlsOpenSegment* open = index.OpenSegment();
    if (open == nullptr) {
      return false;
    }
    chosen = open->segment;
    if (stream.frontier > PartStart(chosen, chosen.hls_parts.size())) {
      return false;
    }
    hint = open->part_hint;
    first_part = stream.frontier > chosen.start
                     ? LatestIndependentPart(chosen, stream.frontier)
                     : 0;
  }
  PartCursor cursor;
  cursor.parent = parent;
  cursor.sequence_number = chosen.sequence_number;
  cursor.parent_start = chosen.start;
  cursor.next_part = first_part;
  stream.frontier = PartStart(chosen, first_part);
  cursor.descriptor = PartUnit(chosen, stream.frontier);
  cursor.descriptor.duration = chosen.End() - stream.frontier;
  cursor.descriptor.program_date_time = chosen.program_date_time;
  if (first_part < chosen.hls_parts.size()) {
    cursor.descriptor.uri = chosen.hls_parts[first_part].uri;
  } else if (hint.has_value()) {
    cursor.descriptor.uri = hint->uri;
  }
  stream.cursor = std::move(cursor);
  return true;
}

void SegmentFetcher::Impl::WithdrawHint(Stream& stream) {
  if (!stream.cursor.has_value()) {
    return;
  }
  std::optional<HintState> taken = std::exchange(stream.cursor->hint, {});
  if (!taken.has_value()) {
    return;
  }
  const HintState hint = *std::move(taken);
  bool emitted = true;
  for (auto it = stream.queue.begin(); it != stream.queue.end(); ++it) {
    if (it->kind == ItemKind::kMedia && it->part.has_value() &&
        it->part->hint == hint.id) {
      emitted = hint.confirmed || it->emitted_bytes > 0 ||
                !it->held_chunks.empty() || it->state == ItemState::kDone;
      CancelItem(*it);
      stream.queue.erase(it);
      break;
    }
  }
  stream.refused_hint = std::make_pair(hint.uri, hint.start);
  if (emitted) {
    stream.cursor.reset();
    stream.parent.reset();
    stream.frontier = stream.delivered_until;
  }
}

bool SegmentFetcher::Impl::ReconcileHint(Stream& stream, PartCursor& cursor,
                                         const ParentView& parent) {
  if (!cursor.hint.has_value()) {
    return false;
  }
  HintState& hint = *cursor.hint;
  const std::vector<manifest::HlsPart>& parts = parent.segment.hls_parts;
  bool in_queue = false;
  for (const Item& item : stream.queue) {
    in_queue =
        in_queue || (item.kind == ItemKind::kMedia && item.part.has_value() &&
                     item.part->hint == hint.id);
  }
  if (cursor.next_part >= parts.size()) {
    const bool still_hinted =
        parent.open && parent.hint.has_value() && SameHint(hint, *parent.hint);
    if (hint.confirmed) {
      if (!in_queue) {
        cursor.hint.reset();
      }
      return false;
    }
    if (still_hinted) {
      return false;
    }
    WithdrawHint(stream);
    return true;
  }
  const manifest::HlsPart& part = parts[cursor.next_part];
  if (!HintCovers(hint, part)) {
    if (hint.confirmed) {
      cursor.hint.reset();
    } else {
      WithdrawHint(stream);
    }
    return true;
  }
  hint.confirmed = true;
  ++cursor.next_part;
  stream.frontier = stream.frontier + part.duration;
  for (Item& item : stream.queue) {
    if (item.kind == ItemKind::kMedia && item.part.has_value() &&
        item.part->hint == hint.id) {
      item.segment.duration = item.segment.duration + part.duration;
    }
  }
  if (!in_queue) {
    stream.delivered_until = std::max(stream.delivered_until, stream.frontier);
  }
  return true;
}

SegmentFetcher::Impl::PartStep SegmentFetcher::Impl::PlanPart(
    StreamKind kind, Stream& stream, const manifest::SegmentIndex& index,
    const LoadWindow& window, const QueueTotals& totals) {
  if (!stream.cursor.has_value() &&
      !BeginParent(stream, index, ++next_parent_id_)) {
    return PartStep::kNone;
  }
  if (!stream.cursor.has_value()) {
    return PartStep::kNone;
  }
  PartCursor& cursor = *stream.cursor;
  const std::optional<ParentView> found =
      FindParent(index, cursor.sequence_number);
  if (!found.has_value() || found->segment.start != cursor.parent_start) {
    stream.cursor.reset();
    return PartStep::kProgress;
  }
  const ParentView& view = *found;
  if (ReconcileHint(stream, cursor, view)) {
    return PartStep::kProgress;
  }
  const std::vector<manifest::HlsPart>& parts = view.segment.hls_parts;
  if (cursor.next_part < parts.size()) {
    const manifest::HlsPart& part = parts[cursor.next_part];
    if (part.gap) {
      ++cursor.next_part;
      stream.frontier = stream.frontier + part.duration;
      return PartStep::kProgress;
    }
    if (stream.frontier >= window.prefetch_until) {
      return PartStep::kBlocked;
    }
    manifest::Segment unit = PartUnit(view.segment, stream.frontier);
    unit.duration = part.duration;
    unit.uri = part.uri;
    unit.byte_range = part.byte_range;
    unit.key_index = part.key_index;
    const uint64_t estimate = EstimateBytes(*stream.selection.track, unit);
    if (!FitsMediaByteBudget(window.byte_budget, totals.bytes, estimate)) {
      return PartStep::kBlocked;
    }
    const absl::Status queued = QueueMedia(stream, index, unit, estimate);
    if (!queued.ok()) {
      Fail(kind, queued);
      return PartStep::kFailed;
    }
    stream.queue.back().part = PartRef{.parent = cursor.parent,
                                       .descriptor = cursor.descriptor,
                                       .hint = 0,
                                       .open_range_from = std::nullopt};
    ++cursor.next_part;
    return PartStep::kProgress;
  }
  if (!view.open) {
    stream.frontier = view.segment.End();
    stream.cursor.reset();
    return PartStep::kProgress;
  }
  if (cursor.hint.has_value() || !config_.hls_preload_hints ||
      !view.hint.has_value() || stream.frontier >= window.prefetch_until) {
    return PartStep::kWait;
  }
  if (window.byte_budget == 0) {
    return PartStep::kBlocked;
  }
  const manifest::HlsPreloadHint& hint = *view.hint;
  const std::int64_t start = hint.byte_range_start.value_or(0);
  if (stream.refused_hint.has_value() &&
      stream.refused_hint->first == hint.uri &&
      stream.refused_hint->second == start) {
    return PartStep::kWait;
  }
  manifest::Segment unit = PartUnit(view.segment, stream.frontier);
  unit.uri = hint.uri;
  if (hint.byte_range_length.has_value()) {
    unit.byte_range =
        manifest::ByteRange{.offset = start, .length = *hint.byte_range_length};
  }
  const absl::Status queued = QueueMedia(stream, index, unit, 0);
  if (!queued.ok()) {
    Fail(kind, queued);
    return PartStep::kFailed;
  }
  const uint64_t id = ++next_hint_id_;
  stream.queue.back().part = PartRef{
      .parent = cursor.parent,
      .descriptor = cursor.descriptor,
      .hint = id,
      .open_range_from = !hint.byte_range_length.has_value() && start > 0
                             ? std::optional<std::int64_t>(start)
                             : std::nullopt};
  cursor.hint = HintState{.id = id,
                          .uri = hint.uri,
                          .start = start,
                          .length = hint.byte_range_length,
                          .received_end = std::nullopt,
                          .confirmed = false};
  return PartStep::kProgress;
}

void SegmentFetcher::Impl::EndFinishedParent(StreamKind kind) {
  Stream& stream = StreamOf(kind);
  if (!stream.parent.has_value() ||
      (stream.cursor.has_value() &&
       stream.cursor->parent == stream.parent->parent)) {
    return;
  }
  for (const Item& item : stream.queue) {
    if (item.kind == ItemKind::kMedia && item.part.has_value() &&
        item.part->parent == stream.parent->parent) {
      return;
    }
  }
  const ParentDelivery finished = *std::move(stream.parent);
  stream.parent.reset();
  deps_.sink->OnMediaSegmentEnd(
      MediaSegmentEndData{.kind = kind,
                          .track = finished.track,
                          .generation = finished.generation,
                          .segment = finished.descriptor});
}

void SegmentFetcher::Impl::EmitPartChunk(StreamKind kind, Item& item,
                                         penumbra::SharedBytes bytes) {
  if (!item.part.has_value()) {
    return;
  }
  const PartRef part = *item.part;
  const manifest::TrackId track = item.track;
  item.emitted_bytes += bytes.size();
  Stream& stream = StreamOf(kind);
  const uint64_t generation = stream.generation;
  if (stream.parent.has_value() && stream.parent->parent != part.parent) {
    const ParentDelivery finished = *stream.parent;
    stream.parent.reset();
    deps_.sink->OnMediaSegmentEnd(
        MediaSegmentEndData{.kind = kind,
                            .track = finished.track,
                            .generation = finished.generation,
                            .segment = finished.descriptor});
    if (stream.generation != generation) {
      return;
    }
  }
  if (!stream.parent.has_value()) {
    stream.parent = ParentDelivery{.parent = part.parent,
                                   .generation = generation,
                                   .track = track,
                                   .descriptor = part.descriptor,
                                   .emitted_bytes = 0};
  }
  ParentDelivery& delivery = *stream.parent;
  const uint64_t offset = std::exchange(delivery.emitted_bytes,
                                        delivery.emitted_bytes + bytes.size());
  deps_.sink->OnMediaChunk(
      MediaSegmentChunkData{.kind = kind,
                            .track = delivery.track,
                            .generation = delivery.generation,
                            .segment = delivery.descriptor,
                            .offset = offset,
                            .bytes = std::move(bytes),
                            .sample_aes = SampleAesKeyFor(kind, item)});
}

bool SegmentFetcher::Impl::DropFailedHint(uint64_t id, StreamKind kind) {
  Stream& stream = StreamOf(kind);
  Item* failed = FindItem(kind, id);
  if (failed == nullptr || !failed->part.has_value() ||
      failed->part->hint == 0) {
    return false;
  }
  if (stream.cursor.has_value() && stream.cursor->hint.has_value() &&
      stream.cursor->hint->id == failed->part->hint) {
    WithdrawHint(stream);
  } else {
    const uint64_t hint = failed->part->hint;
    CancelItem(*failed);
    std::erase_if(stream.queue, [hint](const Item& item) {
      return item.kind == ItemKind::kMedia && item.part.has_value() &&
             item.part->hint == hint;
    });
  }
  Schedule();
  return true;
}

SegmentFetcher::Impl::PartStep SegmentFetcher::Impl::PlanSegment(
    StreamKind kind, Stream& stream, const manifest::SegmentIndex& index,
    const LoadWindow& window, const QueueTotals& totals) {
  const auto position = LocateNext(index, stream.frontier);
  if (!position.has_value()) {
    return PartStep::kWait;
  }
  const manifest::Segment segment = index.At(*position);
  if (segment.End() <= stream.frontier) {
    return PartStep::kBlocked;
  }
  if (segment.start >= window.prefetch_until &&
      (!segment.gap || stream.selection.dynamic)) {
    return PartStep::kBlocked;
  }
  if (segment.gap) {
    stream.frontier = segment.End();
    return PartStep::kProgress;
  }
  const uint64_t estimate = EstimateBytes(*stream.selection.track, segment);
  if (!FitsMediaByteBudget(window.byte_budget, totals.bytes, estimate)) {
    return PartStep::kBlocked;
  }
  const absl::Status queued = QueueMedia(stream, index, segment, estimate);
  if (!queued.ok()) {
    Fail(kind, queued);
    return PartStep::kFailed;
  }
  return PartStep::kProgress;
}

bool SegmentFetcher::Impl::PlanMedia(StreamKind kind, Stream& stream,
                                     const manifest::SegmentIndex& index) {
  stream.waiting = false;
  if (stream.restart.has_value()) {
    stream.frontier = RestartStart(index, *stream.restart);
    stream.delivered_until = stream.frontier;
    stream.restart.reset();
  }
  bool changed = false;
  const LoadWindow window = deps_.policy->WindowFor(kind);
  const bool parts = PartsEnabled(kind, stream);
  if (!parts) {
    stream.cursor.reset();
  }
  for (;;) {
    const QueueTotals totals = TotalsOf(stream);
    if (totals.media_items >=
        std::min(window.max_queued_segments,
                 config_.max_queued_segments_per_stream)) {
      break;
    }
    PartStep step =
        parts ? PlanPart(kind, stream, index, window, totals) : PartStep::kNone;
    if (step == PartStep::kNone) {
      step = PlanSegment(kind, stream, index, window, totals);
    }
    if (step == PartStep::kProgress) {
      changed = true;
      continue;
    }
    if (step == PartStep::kFailed) {
      return true;
    }
    if (step == PartStep::kWait) {
      stream.waiting = stream.selection.dynamic;
      changed = QueueSuccessorInit(stream) || changed;
    }
    break;
  }
  return changed;
}

bool SegmentFetcher::Impl::QueueSuccessorInit(Stream& stream) {
  if (!stream.successor.has_value() || stream.successor->track == nullptr) {
    return false;
  }
  if (stream.selection.dynamic && !stream.selection.period_closed &&
      !(stream.selection.period_end.has_value() &&
        stream.frontier >= *stream.selection.period_end)) {
    return false;
  }
  const StreamSuccessor& successor = *stream.successor;
  const manifest::SegmentIndex* index = successor.track->segments.Index();
  if (index == nullptr) {
    return false;
  }
  const auto position = LocateNext(*index, successor.start);
  if (!position.has_value()) {
    return false;
  }
  const manifest::Segment segment = index->At(*position);
  if (!segment.init_index.has_value() ||
      *segment.init_index >= index->InitSections().size()) {
    return false;
  }
  const manifest::InitSection& section =
      index->InitSections()[*segment.init_index];
  if (section.key_index.has_value()) {
    return false;
  }
  auto url = ResolveUrl(successor.base_url, section.uri);
  if (!url.ok()) {
    return false;
  }
  std::string key = InitCacheKey(*url, section.byte_range);
  if (stream.prefetched_init_key == key) {
    return false;
  }
  stream.prefetched_init_key = key;
  if (stream.last_init_key == key || cache_.Find(key).has_value() ||
      std::ranges::any_of(stream.queue, [&](const Item& queued) {
        return queued.kind == ItemKind::kInit && queued.cache_key == key;
      })) {
    return false;
  }
  Item item;
  item.kind = ItemKind::kInit;
  item.prefetch = true;
  item.track = successor.track->id;
  item.init = section;
  item.url = *std::move(url);
  item.range = section.byte_range;
  item.cache_key = std::move(key);
  stream.queue.push_back(std::move(item));
  return true;
}

absl::StatusOr<KeyTarget> SegmentFetcher::Impl::QueueKey(
    Stream& stream, const manifest::SegmentIndex& index,
    std::optional<std::uint32_t> key_index,
    std::set<std::string>& queued_keys) {
  if (!key_index.has_value()) {
    return KeyTarget{};
  }
  if (*key_index >= index.KeyReferences().size()) {
    return absl::InvalidArgumentError("segment key index is out of range");
  }
  const manifest::KeyReference& reference = index.KeyReferences()[*key_index];
  if (reference.key_format != "identity") {
    return absl::UnimplementedError("HLS key format is unsupported");
  }
  auto key_url = ResolveUrl(stream.media_base_url, reference.uri);
  if (!key_url.ok()) {
    return key_url.status();
  }
  if (IsHttpsUrl(stream.media_base_url) && IsHttpUrl(*key_url) &&
      !config_.allow_insecure_key_uri) {
    return absl::PermissionDeniedError(
        "an HTTPS playlist cannot fetch an HTTP key URI");
  }
  KeyTarget target{.uri = *key_url,
                   .cache_key = KeyCacheKey(*key_url, reference)};
  if (key_cache_.contains(target.cache_key) ||
      queued_keys.contains(target.cache_key)) {
    queued_keys.insert(target.cache_key);
    return target;
  }
  const bool already_queued =
      std::ranges::any_of(stream.queue, [&](const Item& queued) {
        return queued.kind == ItemKind::kKey &&
               queued.key_cache_key == target.cache_key;
      });
  if (!already_queued) {
    Item key;
    key.kind = ItemKind::kKey;
    key.key_uri = target.uri;
    key.key_cache_key = target.cache_key;
    key.url = target.uri;
    stream.queue.push_back(std::move(key));
  }
  queued_keys.insert(target.cache_key);
  return target;
}

absl::Status SegmentFetcher::Impl::QueueMedia(
    Stream& stream, const manifest::SegmentIndex& index,
    const manifest::Segment& segment, uint64_t estimate) {
  std::set<std::string> queued_keys;
  KeyTarget init_key;
  if (segment.init_index.has_value()) {
    if (*segment.init_index >= index.InitSections().size()) {
      return absl::InvalidArgumentError("segment init index is out of range");
    }
    const manifest::InitSection& section =
        index.InitSections()[*segment.init_index];
    auto target = QueueKey(stream, index, section.key_index, queued_keys);
    if (!target.ok()) {
      return target.status();
    }
    init_key = std::move(*target);
  }
  auto media_target = QueueKey(stream, index, segment.key_index, queued_keys);
  if (!media_target.ok()) {
    return media_target.status();
  }
  if (segment.init_index.has_value()) {
    const manifest::InitSection& section =
        index.InitSections()[*segment.init_index];
    auto url = ResolveUrl(stream.media_base_url, section.uri);
    if (!url.ok()) {
      return url.status();
    }
    std::string key = InitCacheKey(*url, section.byte_range);
    if (!init_key.cache_key.empty()) {
      key += "#hls-key=";
      key += init_key.cache_key;
    }
    if (stream.last_init_key != key) {
      Item init;
      init.kind = ItemKind::kInit;
      init.track = stream.selection.track->id;
      init.init = section;
      init.sequence_number = segment.sequence_number;
      init.required_key_uri = init_key.uri;
      init.required_key_cache_key = init_key.cache_key;
      if (section.key_index.has_value()) {
        init.key_reference = index.KeyReferences()[*section.key_index];
      }
      init.url = *std::move(url);
      init.range = section.byte_range;
      init.cache_key = key;
      if (stream.combined_init.has_value() &&
          stream.combined_init->first == key) {
        init.state = ItemState::kDone;
        init.from_cache = true;
        init.bytes = stream.combined_init->second;
      } else if (auto cached = cache_.Find(key)) {
        init.state = ItemState::kDone;
        init.from_cache = true;
        init.bytes = *std::move(cached);
      }
      stream.queue.push_back(std::move(init));
      stream.last_init_key = std::move(key);
    }
  }
  auto url = ResolveUrl(stream.media_base_url, segment.uri);
  if (!url.ok()) {
    return url.status();
  }
  Item media;
  media.kind = ItemKind::kMedia;
  media.track = stream.selection.track->id;
  media.segment = segment;
  media.required_key_uri = media_target->uri;
  media.required_key_cache_key = media_target->cache_key;
  if (segment.key_index.has_value()) {
    media.key_reference = index.KeyReferences()[*segment.key_index];
  }
  if (segment.uri == manifest::kBaseUrlReference) {
    media.segment.uri = *url;
  }
  media.url = *std::move(url);
  media.range = segment.byte_range;
  media.estimated_bytes = estimate;
  stream.frontier = segment.End();
  stream.queue.push_back(std::move(media));
  return absl::OkStatus();
}

std::vector<SegmentFetcher::Impl::Candidate>
SegmentFetcher::Impl::CollectCandidates() const {
  std::vector<Candidate> candidates;
  for (const StreamKind kind : kAllKinds) {
    const Stream& stream = StreamOf(kind);
    if (!stream.selected || !stream.error.ok()) {
      continue;
    }
    const LoadWindow window = deps_.policy->WindowFor(kind);
    for (size_t i = 0; i < stream.queue.size(); ++i) {
      const Item& item = stream.queue.at(i);
      if (item.state != ItemState::kQueued || AwaitsDemand(item) ||
          (item.kind == ItemKind::kMedia && window.byte_budget == 0)) {
        continue;
      }
      Candidate candidate;
      candidate.stream = Slot(kind);
      candidate.item = i;
      candidate.generation = stream.generation;
      candidate.request_class = ClassFor(item, window);
      candidate.rank = ClassRank(candidate.request_class);
      candidate.start = item.kind == ItemKind::kMedia ? item.segment.start
                                                      : MediaTime::Zero();
      candidates.push_back(candidate);
    }
  }
  std::ranges::stable_sort(candidates,
                           [](const Candidate& a, const Candidate& b) {
                             if (a.rank != b.rank) {
                               return a.rank < b.rank;
                             }
                             if (a.start != b.start) {
                               return a.start < b.start;
                             }
                             return a.stream < b.stream;
                           });
  return candidates;
}

void SegmentFetcher::Impl::DispatchAll() {
  LUX_TRACE(kNet, "dispatch_requests");
  for (const Candidate& candidate : CollectCandidates()) {
    const StreamKind kind = kAllKinds.at(candidate.stream);
    Stream& stream = StreamOf(kind);
    if (stream.generation != candidate.generation || !stream.error.ok() ||
        candidate.item >= stream.queue.size() ||
        stream.queue.at(candidate.item).state != ItemState::kQueued) {
      continue;
    }
    Item& item = stream.queue.at(candidate.item);
    if (AwaitsDemand(item)) {
      continue;
    }
    if (item.kind != ItemKind::kKey && !item.required_key_cache_key.empty() &&
        !key_cache_.contains(item.required_key_cache_key)) {
      continue;
    }
    if (item.kind == ItemKind::kKey) {
      const auto cached = key_cache_.find(item.key_cache_key);
      if (cached != key_cache_.end()) {
        item.bytes = cached->second.bytes;
        item.state = ItemState::kDone;
        dirty_ = true;
        continue;
      }
      if (pending_key_requests_.contains(item.key_cache_key)) {
        continue;
      }
    }
    if (!MediaSlotFree(kind, candidate.request_class) ||
        !CanStart(candidate.request_class, HostOf(item.url))) {
      continue;
    }
    DispatchItem(kind, item, candidate.request_class);
  }
}

void SegmentFetcher::Impl::DispatchItem(StreamKind kind, Item& item,
                                        RequestClass request_class) {
  if (!media_loading_ && item.combined_init_range.has_value()) {
    item.range = item.location.byte_range;
    item.combined_init_range.reset();
    item.cache_key.clear();
  }
  const absl::Status started = StartItem(kind, item, request_class);
  if (started.ok()) {
    return;
  }
  if (item.prefetch) {
    item.state = ItemState::kDone;
    dirty_ = true;
  } else {
    Fail(kind, started);
  }
}

int SegmentFetcher::Impl::ClassCap(RequestClass request_class) const {
  switch (request_class) {
    case RequestClass::kManifest:
    case RequestClass::kLicence:
      return config_.max_manifest_requests;
    case RequestClass::kInit:
      return config_.max_init_requests;
    case RequestClass::kMedia:
      return config_.max_media_requests;
    case RequestClass::kPrefetch:
      return config_.max_prefetch_requests;
  }
  return 0;
}

bool SegmentFetcher::Impl::CanStart(RequestClass request_class,
                                    const std::string& host) const {
  if (std::cmp_greater_equal(requests_.size(),
                             config_.max_concurrent_requests)) {
    return false;
  }
  if (class_counts_.at(static_cast<size_t>(request_class)) >=
      ClassCap(request_class)) {
    return false;
  }
  const auto found = host_counts_.find(host);
  return found == host_counts_.end() ||
         found->second < config_.max_concurrent_requests_per_host;
}

const manifest::KeyReference* SegmentFetcher::Impl::KeyReferenceFor(
    StreamKind kind, const Item& item) {
  if (item.key_reference.has_value()) {
    return &*item.key_reference;
  }
  const manifest::SegmentIndex* index = StreamOf(kind).provider.Index();
  const std::optional<std::uint32_t> key_index = item.kind == ItemKind::kInit
                                                     ? item.init.key_index
                                                     : item.segment.key_index;
  if (index == nullptr || !key_index.has_value() ||
      *key_index >= index->KeyReferences().size()) {
    return nullptr;
  }
  return &index->KeyReferences()[*key_index];
}

std::vector<std::uint8_t> SegmentFetcher::Impl::KeyIv(
    const manifest::KeyReference& reference, const Item& item) {
  if (!reference.iv.empty()) {
    return reference.iv;
  }
  return SequenceIv(item.kind == ItemKind::kInit
                        ? item.sequence_number
                        : item.segment.sequence_number);
}

std::optional<SampleAesKey> SegmentFetcher::Impl::SampleAesKeyFor(
    StreamKind kind, const Item& item) {
  if (item.required_key_cache_key.empty()) {
    return std::nullopt;
  }
  const manifest::KeyReference* reference = KeyReferenceFor(kind, item);
  const auto key = key_cache_.find(item.required_key_cache_key);
  if (reference == nullptr || key == key_cache_.end() ||
      !IsSampleEncryption(reference->method)) {
    return std::nullopt;
  }
  return SampleAesKey{.key = key->second.bytes,
                      .iv = KeyIv(*reference, item),
                      .method = reference->method};
}

absl::Status SegmentFetcher::Impl::PrepareDecryption(StreamKind kind,
                                                     const Item& item,
                                                     Request& tracked) {
  if ((item.kind != ItemKind::kInit && item.kind != ItemKind::kMedia) ||
      item.required_key_cache_key.empty()) {
    return absl::OkStatus();
  }
  const auto key = key_cache_.find(item.required_key_cache_key);
  const manifest::KeyReference* reference = KeyReferenceFor(kind, item);
  if (key == key_cache_.end() || reference == nullptr) {
    return absl::FailedPreconditionError("the HLS key is unavailable");
  }
  if (IsSampleEncryption(reference->method)) {
    return absl::OkStatus();
  }
  if (deps_.crypto == nullptr) {
    return MediaCorruptStatus();
  }
  const std::vector<std::uint8_t> iv = KeyIv(*reference, item);
  tracked.decryptor =
      deps_.crypto->CreateAes128CbcDecryptor(key->second.bytes.span(), iv);
  if (tracked.decryptor == nullptr) {
    return MediaCorruptStatus();
  }
  tracked.decrypting = true;
  return absl::OkStatus();
}

absl::Status SegmentFetcher::Impl::StartItem(StreamKind kind, Item& item,
                                             RequestClass request_class) {
  penumbra::HttpRequest request;
  request.url = item.url;
  request.request_class = request_class;
  request.priority = PriorityFor(request_class);
  request.include_credentials = config_.include_credentials;
  request.connect_timeout = config_.connect_timeout;
  Request tracked;
  absl::Status cmcd_status =
      MaybeAddCmcd(request, config_.cmcd, kind, item,
                   StreamOf(kind).selection.track->bandwidth_bps,
                   StreamOf(kind).selection.dynamic, tracked.injected_cmcd);
  if (!cmcd_status.ok()) {
    return cmcd_status;
  }
  tracked.kind = kind;
  tracked.request_class = request_class;
  tracked.link_measured = item.kind != ItemKind::kIndex;
  tracked.host = HostOf(item.url);
  tracked.url = item.url;
  tracked.wire_url = request.url;
  if (item.kind == ItemKind::kKey) {
    tracked.key_uri = item.key_cache_key;
  }
  absl::Status decrypt_status = PrepareDecryption(kind, item, tracked);
  if (!decrypt_status.ok()) {
    return decrypt_status;
  }
  ResetStreamedState(item);
  const manifest::KeyReference* key_reference = KeyReferenceFor(kind, item);
  tracked.stream_media =
      item.kind == ItemKind::kMedia &&
      (item.part.has_value() ||
       ((key_reference == nullptr ||
         !IsSampleEncryption(key_reference->method)) &&
        deps_.sink->SupportsStreamingMedia(kind, item.track)));
  if (item.part.has_value() && item.part->open_range_from.has_value()) {
    request.range = penumbra::ByteRange{
        .offset = static_cast<uint64_t>(*item.part->open_range_from),
        .length = std::nullopt};
    tracked.expect_partial = true;
  }
  if (item.range.has_value()) {
    if (!ValidRange(*item.range)) {
      return absl::InvalidArgumentError("invalid byte range");
    }
    request.range = penumbra::ByteRange{
        .offset = static_cast<uint64_t>(item.range->offset),
        .length = static_cast<uint64_t>(item.range->length)};
    tracked.expect_partial = true;
    tracked.expected_length = static_cast<uint64_t>(item.range->length);
  }
  const uint64_t id = ++next_request_id_;
  auto callbacks =
      std::make_shared<Callbacks>(weak_from_this(), deps_.runner, id);
  auto handle =
      deps_.transport->Start(std::move(request), std::move(callbacks));
  if (!handle.ok()) {
    return handle.status();
  }
  tracked.handle = *std::move(handle);
  const absl::Duration first_byte_limit =
      config_.connect_timeout + config_.read_timeout;
  if (deps_.clock != nullptr) {
    tracked.idle_deadline = deps_.clock->NowTicks() + first_byte_limit;
  }
  ++class_counts_.at(static_cast<size_t>(request_class));
  ++host_counts_[tracked.host];
  requests_.emplace(id, std::move(tracked));
  LUX_TRACE_INSTANT(kNet, "request_started");
  LUX_TRACE_COUNTER(kNet, "in_flight_requests", requests_.size());
  if (item.kind == ItemKind::kKey) {
    pending_key_requests_.emplace(item.key_cache_key, id);
    LUX_TRACE_INSTANT(kNet, "key_requested");
    LUX_LOG(kNet, kDebug).Field("url", item.url) << "segment key requested";
  }
  item.state = ItemState::kInFlight;
  item.request_id = id;
  ArmIdleTimer(id, config_.read_timeout);
  return absl::OkStatus();
}

void SegmentFetcher::Impl::ArmIdleTimer(uint64_t id, absl::Duration delay) {
  if (deps_.clock == nullptr) {
    return;
  }
  deps_.runner->PostDelayedTask(
      [impl = weak_from_this(), id] {
        if (const std::shared_ptr<Impl> target = impl.lock()) {
          target->HandleIdleTimer(id);
        }
      },
      delay);
}

void SegmentFetcher::Impl::ExtendIdleDeadline(Request& request) const {
  if (deps_.clock != nullptr) {
    request.idle_deadline = deps_.clock->NowTicks() + config_.read_timeout;
  }
}

void SegmentFetcher::Impl::HandleIdleTimer(uint64_t id) {
  assert(sequence_.CalledOnValidSequence());
  const auto found = requests_.find(id);
  if (found == requests_.end()) {
    return;
  }
  const base::TimeTicks now = deps_.clock->NowTicks();
  if (now < found->second.idle_deadline) {
    ArmIdleTimer(
        id, std::min(found->second.idle_deadline - now, config_.read_timeout));
    return;
  }
  FetchFailure failure;
  failure.url = found->second.url;
  failure.request_class = found->second.request_class;
  if (found->second.http_status.has_value()) {
    failure.http_status = *found->second.http_status;
  }
  FailRequest(id,
              AttachFetchFailure(
                  absl::DeadlineExceededError(absl::StrCat(
                      "no response data for ",
                      absl::ToInt64Milliseconds(config_.read_timeout), " ms")),
                  failure));
}

void SegmentFetcher::Impl::ReleaseRequest(uint64_t id, bool cancel) {
  const auto found = requests_.find(id);
  if (found == requests_.end()) {
    return;
  }
  if (cancel) {
    found->second.handle->Cancel();
  }
  if (found->second.metered) {
    link_meter_.OnAbandoned(id, found->second.last_arrival);
  }
  if (!found->second.key_uri.empty()) {
    const auto pending = pending_key_requests_.find(found->second.key_uri);
    if (pending != pending_key_requests_.end() && pending->second == id) {
      pending_key_requests_.erase(pending);
    }
  }
  --class_counts_.at(static_cast<size_t>(found->second.request_class));
  const auto host = host_counts_.find(found->second.host);
  if (host != host_counts_.end() && --host->second == 0) {
    host_counts_.erase(host);
  }
  requests_.erase(found);
  LUX_TRACE_COUNTER(kNet, "in_flight_requests", requests_.size());
}

void SegmentFetcher::Impl::ResetStreamedState(Item& item) {
  item.emitted_bytes = 0;
  item.emit_generation = 0;
  item.held_chunks.clear();
  item.end_pending = false;
}

void SegmentFetcher::Impl::CancelItem(Item& item) {
  if (item.state == ItemState::kInFlight) {
    ReleaseRequest(item.request_id, true);
    item.state = ItemState::kQueued;
    ResetStreamedState(item);
  }
}

void SegmentFetcher::Impl::CancelAll(Stream& stream) {
  for (Item& item : stream.queue) {
    CancelItem(item);
  }
  stream.queue.clear();
  stream.cursor.reset();
  stream.parent.reset();
  stream.refused_hint.reset();
}

void SegmentFetcher::Impl::Fail(StreamKind kind, absl::Status status) {
  Stream& stream = StreamOf(kind);
  CancelAll(stream);
  stream.error = status;
  stream.waiting = false;
  deps_.sink->OnStreamError(kind, stream.generation, std::move(status));
}

void SegmentFetcher::Impl::FailRequest(uint64_t id, absl::Status status) {
  const auto found = requests_.find(id);
  if (found == requests_.end()) {
    return;
  }
  if (!GetFetchFailure(status).has_value()) {
    FetchFailure failure;
    failure.url = found->second.url;
    failure.request_class = found->second.request_class;
    status = AttachFetchFailure(std::move(status), failure);
  }
  const StreamKind request_kind = found->second.kind;
  const std::string key_cache_key = found->second.key_uri;
  if (DropFailedHint(id, request_kind)) {
    return;
  }
  if (Item* failed_item = FindItem(request_kind, id);
      failed_item != nullptr && failed_item->prefetch) {
    failed_item->state = ItemState::kDone;
    ReleaseRequest(id, true);
    Schedule();
    return;
  }
  if (key_cache_key.empty()) {
    Fail(request_kind, std::move(status));
    return;
  }
  bool failed = false;
  for (const StreamKind kind : kAllKinds) {
    const bool waiting_for_key =
        std::ranges::any_of(StreamOf(kind).queue, [&](const Item& item) {
          return item.kind == ItemKind::kKey &&
                 item.key_cache_key == key_cache_key;
        });
    if (waiting_for_key) {
      Fail(kind, status);
      failed = true;
    }
  }
  if (!failed) {
    Fail(request_kind, std::move(status));
  }
}

Item* SegmentFetcher::Impl::FindItem(StreamKind kind, uint64_t request_id) {
  for (Item& item : StreamOf(kind).queue) {
    if (item.state == ItemState::kInFlight && item.request_id == request_id) {
      return &item;
    }
  }
  return nullptr;
}

void SegmentFetcher::Impl::HandleResponse(
    uint64_t id, const penumbra::HttpResponseHead& head) {
  assert(sequence_.CalledOnValidSequence());
  const auto found = requests_.find(id);
  if (found == requests_.end()) {
    return;
  }
  ExtendIdleDeadline(found->second);
  found->second.http_status = head.status;
  const bool partial = found->second.expect_partial;
  FetchFailure failure;
  failure.url = found->second.url;
  failure.request_class = found->second.request_class;
  failure.http_status = head.status;
  if (head.status < 200 || head.status > 299) {
    failure.retry_after = ParseRetryAfter(head.headers);
    FailRequest(
        id, AttachFetchFailure(
                HttpStatusError(head.status, failure.request_class), failure));
    return;
  }
  if (partial && head.status != 206) {
    FailRequest(
        id,
        AttachFetchFailure(
            absl::InvalidArgumentError("the byte range was ignored"), failure));
    return;
  }
  found->second.response_url = head.final_url;
  const source::CmsdHints cmsd = source::CmsdHintsFromHeaders(head.headers);
  found->second.cmsd_estimated_throughput_kbps = cmsd.estimated_throughput_kbps;
  found->second.cmsd_max_bitrate_kbps = cmsd.max_bitrate_kbps;
}

void SegmentFetcher::Impl::HandleChunk(uint64_t id, penumbra::HttpChunk chunk) {
  assert(sequence_.CalledOnValidSequence());
  const auto found = requests_.find(id);
  if (found == requests_.end()) {
    return;
  }
  Request& request = found->second;
  ExtendIdleDeadline(request);
  if (chunk.data.size() >
          std::numeric_limits<uint64_t>::max() - request.bytes ||
      (request.expected_length.has_value() &&
       (request.bytes > *request.expected_length ||
        chunk.data.size() > *request.expected_length - request.bytes))) {
    FailRequest(id,
                absl::DataLossError("the response body has the wrong size"));
    return;
  }
  request.bytes += chunk.data.size();
  if (request.link_measured) {
    request.metered = true;
    request.last_arrival = chunk.arrival_time;
    link_meter_.OnBytes(id, chunk.data.size(), chunk.arrival_time);
    RecordChunkArrival(request, chunk);
  }
  if (request.decrypting) {
    const penumbra::CryptoResult result =
        request.decryptor->Update(chunk.data.span());
    if (!result.ok) {
      FailRequest(id, MediaCorruptStatus());
      return;
    }
    if (request.stream_media) {
      if (!result.bytes.empty()) {
        Item* item = FindItem(request.kind, id);
        if (item != nullptr) {
          StreamMediaChunk(request.kind, *item,
                           penumbra::SharedBytes::Adopt(result.bytes));
        }
      }
    } else {
      request.plaintext.insert(request.plaintext.end(), result.bytes.begin(),
                               result.bytes.end());
    }
  } else if (request.stream_media) {
    Item* item = FindItem(request.kind, id);
    if (item != nullptr) {
      StreamMediaChunk(request.kind, *item, std::move(chunk.data));
    }
  } else {
    request.parts.push_back(std::move(chunk.data));
  }
}

void SegmentFetcher::Impl::EmitMediaChunk(StreamKind kind, Item& item,
                                          penumbra::SharedBytes bytes) {
  if (item.part.has_value()) {
    EmitPartChunk(kind, item, std::move(bytes));
    return;
  }
  if (item.emitted_bytes == 0) {
    item.emit_generation = StreamOf(kind).generation;
  }
  const uint64_t offset =
      std::exchange(item.emitted_bytes, item.emitted_bytes + bytes.size());
  deps_.sink->OnMediaChunk(
      MediaSegmentChunkData{.kind = kind,
                            .track = item.track,
                            .generation = item.emit_generation,
                            .segment = item.segment,
                            .offset = offset,
                            .bytes = std::move(bytes),
                            .sample_aes = std::nullopt});
}

void SegmentFetcher::Impl::StreamMediaChunk(StreamKind kind, Item& item,
                                            penumbra::SharedBytes bytes) {
  const Stream& stream = StreamOf(kind);
  if (item.held_chunks.empty() && !stream.queue.empty() &&
      &stream.queue.front() == &item) {
    EmitMediaChunk(kind, item, std::move(bytes));
    return;
  }
  item.held_chunks.push_back(std::move(bytes));
}

void SegmentFetcher::Impl::FlushHeldChunks(StreamKind kind) {
  Stream& stream = StreamOf(kind);
  if (stream.queue.empty()) {
    return;
  }
  Item& front = stream.queue.front();
  if (front.state != ItemState::kInFlight || front.held_chunks.empty()) {
    return;
  }
  std::vector<penumbra::SharedBytes> held = std::move(front.held_chunks);
  front.held_chunks.clear();
  const uint64_t generation = stream.generation;
  for (penumbra::SharedBytes& bytes : held) {
    EmitMediaChunk(kind, front, std::move(bytes));
    if (StreamOf(kind).generation != generation) {
      return;
    }
  }
}

void SegmentFetcher::Impl::FinishHeldSegment(StreamKind kind, Item& item) {
  if (!item.end_pending) {
    return;
  }
  for (penumbra::SharedBytes& bytes : item.held_chunks) {
    EmitMediaChunk(kind, item, std::move(bytes));
  }
  item.held_chunks.clear();
  if (!item.part.has_value()) {
    EndStreamedSegment(kind, item);
  }
}

void SegmentFetcher::Impl::EndStreamedSegment(StreamKind kind,
                                              const Item& item) {
  deps_.sink->OnMediaSegmentEnd(MediaSegmentEndData{
      .kind = kind,
      .track = item.track,
      .generation = item.emitted_bytes > 0 ? item.emit_generation
                                           : StreamOf(kind).generation,
      .segment = item.segment});
}

void SegmentFetcher::Impl::ReportResponseHints(StreamKind kind,
                                               const Request& request) const {
  if (deps_.timing == nullptr ||
      request.request_class != RequestClass::kMedia) {
    return;
  }
  deps_.timing->OnResponseHints(ResponseHints{
      .kind = kind,
      .request_class = request.request_class,
      .cmsd_estimated_throughput_kbps = request.cmsd_estimated_throughput_kbps,
      .cmsd_max_bitrate_kbps = request.cmsd_max_bitrate_kbps});
}

void SegmentFetcher::Impl::RecordTransferSample(
    uint64_t id, StreamKind kind, Request& request,
    const penumbra::HttpMetrics& metrics) {
  if (!request.link_measured) {
    return;
  }
  ReportResponseHints(kind, request);
  request.metered = false;
  std::optional<abr::LinkInterval> network;
  if (metrics.network_interval.has_value()) {
    network = abr::LinkInterval{.start = metrics.network_interval->start,
                                .end = metrics.network_interval->end};
  }
  const bool bursts = MeasureAsBursts(request, metrics);
  std::optional<abr::LinkSample> link;
  if (bursts) {
    link = link_meter_.OnExcluded(id);
  } else {
    link = link_meter_.OnComplete(
        id, abr::LinkTransferTiming{.request_start = metrics.request_start,
                                    .response_start = metrics.response_start,
                                    .completion = metrics.completion,
                                    .cache_hit = metrics.cache_hit,
                                    .coarse_timing = metrics.coarse_timing,
                                    .network_interval = network});
  }
  if (deps_.timing == nullptr) {
    return;
  }
  if (bursts && !metrics.cache_hit) {
    const std::optional<abr::internal::ActiveTransferMeasurement> measured =
        abr::internal::MeasureActiveTransfer(request.chunk_arrivals,
                                             config_.chunk_burst_gap,
                                             config_.chunk_min_burst_bytes);
    if (measured.has_value()) {
      deps_.timing->OnTransferSample(
          TransferSample{.kind = kind,
                         .request_class = request.request_class,
                         .bytes = measured->bytes,
                         .time_to_first_byte = absl::ZeroDuration(),
                         .transfer_time = measured->active_transfer_time,
                         .coarse_timing = false});
    }
  }
  if (!link.has_value()) {
    return;
  }
  deps_.timing->OnTransferSample(
      TransferSample{.kind = kind,
                     .request_class = request.request_class,
                     .bytes = link->bytes,
                     .time_to_first_byte = link->time_to_first_byte,
                     .transfer_time = link->busy_time,
                     .coarse_timing = metrics.coarse_timing});
}

void SegmentFetcher::Impl::RecordChunkArrival(
    Request& request, const penumbra::HttpChunk& chunk) const {
  if (config_.chunk_measurement == ChunkMeasurement::kRequest ||
      chunk.data.empty() || !request.chunk_arrivals_complete) {
    return;
  }
  if (request.chunk_arrivals.size() >= kMaxRecordedChunks) {
    request.chunk_arrivals.clear();
    request.chunk_arrivals_complete = false;
    return;
  }
  if (!request.chunk_arrivals.empty() &&
      chunk.arrival_time - request.chunk_arrivals.back().arrival_time >
          config_.chunk_burst_gap) {
    request.idle_gap_seen = true;
  }
  request.chunk_arrivals.push_back(abr::internal::ChunkArrival{
      .bytes = chunk.data.size(), .arrival_time = chunk.arrival_time});
}

bool SegmentFetcher::Impl::MeasureAsBursts(
    const Request& request, const penumbra::HttpMetrics& metrics) const {
  if (config_.chunk_measurement == ChunkMeasurement::kRequest ||
      request.request_class != RequestClass::kMedia || metrics.coarse_timing ||
      !request.chunk_arrivals_complete) {
    return false;
  }
  return config_.chunk_measurement == ChunkMeasurement::kChunkBurst ||
         request.idle_gap_seen;
}

bool SegmentFetcher::Impl::MediaSlotFree(StreamKind kind,
                                         RequestClass request_class) const {
  if (request_class != RequestClass::kMedia) {
    return true;
  }
  if (StreamOf(kind).awaiting_decision) {
    return false;
  }
  const auto in_flight =
      std::ranges::count_if(requests_, [&](const auto& entry) {
        return entry.second.kind == kind &&
               entry.second.request_class == RequestClass::kMedia;
      });
  return std::cmp_less(in_flight, config_.max_media_requests_per_stream);
}

void SegmentFetcher::Impl::HoldMediaSlotForDecision(StreamKind kind) {
  Stream& stream = StreamOf(kind);
  if (stream.awaiting_decision) {
    return;
  }
  stream.awaiting_decision = true;
  const std::weak_ptr<Impl> weak = weak_from_this();
  static_cast<void>(deps_.runner->PostTask([weak, kind] {
    if (const std::shared_ptr<Impl> self = weak.lock()) {
      self->StreamOf(kind).awaiting_decision = false;
      self->Schedule();
    }
  }));
}

absl::Status SegmentFetcher::Impl::FinishBody(Request& request, Item& item) {
  if (!request.decrypting) {
    if (!request.stream_media) {
      item.bytes = AssembleBody(request);
    }
    return absl::OkStatus();
  }
  const penumbra::CryptoResult final = request.decryptor->Finalize();
  if (!final.ok) {
    return MediaCorruptStatus();
  }
  if (request.stream_media) {
    if (!final.bytes.empty()) {
      StreamMediaChunk(request.kind, item,
                       penumbra::SharedBytes::Adopt(final.bytes));
    }
  } else {
    request.plaintext.insert(request.plaintext.end(), final.bytes.begin(),
                             final.bytes.end());
    item.bytes = penumbra::SharedBytes::Adopt(std::move(request.plaintext));
  }
  return absl::OkStatus();
}

void SegmentFetcher::Impl::CacheCompletedItem(const Item& item) {
  if (item.kind == ItemKind::kKey) {
    LUX_TRACE_INSTANT(kNet, "key_received");
    LUX_LOG(kNet, kDebug)
            .Field("url", item.url)
            .Field("bytes", item.bytes.size())
        << "segment key received";
    key_cache_.insert_or_assign(item.key_cache_key,
                                CachedKey{.bytes = item.bytes});
    while (key_cache_.size() > kMaxCachedKeys) {
      key_cache_.erase(key_cache_.begin());
    }
    for (const StreamKind stream_kind : kAllKinds) {
      for (Item& queued : StreamOf(stream_kind).queue) {
        if (queued.kind != ItemKind::kKey ||
            queued.key_cache_key != item.key_cache_key ||
            queued.state != ItemState::kQueued) {
          continue;
        }
        queued.bytes = item.bytes;
        queued.state = ItemState::kDone;
      }
    }
  }
  if (item.kind == ItemKind::kInit) {
    cache_.Insert(item.cache_key, item.bytes);
  }
}

void SegmentFetcher::Impl::HandleComplete(
    uint64_t id, const penumbra::HttpMetrics& metrics) {
  assert(sequence_.CalledOnValidSequence());
  LUX_TRACE(kNet, "request_complete");
  const auto found = requests_.find(id);
  if (found == requests_.end()) {
    return;
  }
  Request& request = found->second;
  const StreamKind kind = request.kind;
  Item* item = FindItem(kind, id);
  if (item == nullptr) {
    ReleaseRequest(id, false);
    return;
  }
  const bool wrong_size =
      request.bytes == 0 ||
      (request.expected_length.has_value() &&
       request.expected_length.value_or(0) != request.bytes);
  if (wrong_size) {
    FailRequest(id,
                absl::DataLossError("the response body has the wrong size"));
    return;
  }
  if (item->kind == ItemKind::kKey && request.bytes != 16) {
    FailRequest(id, absl::DataLossError("the HLS key must contain 16 bytes"));
    return;
  }
  if (item->kind == ItemKind::kIndex &&
      item->location.source ==
          manifest::IndexLocation::Source::kHlsMediaPlaylist) {
    auto index_base_url = HlsIndexBaseUrl(request, *item, metrics);
    if (!index_base_url.ok()) {
      FailRequest(id, index_base_url.status());
      return;
    }
    item->index_base_url = std::move(*index_base_url);
  }
  RecordTransferSample(id, kind, request, metrics);
  const absl::Status finish_status = FinishBody(request, *item);
  if (!finish_status.ok()) {
    FailRequest(id, finish_status);
    return;
  }
  if (request.stream_media) {
    item->streamed = true;
    FlushHeldChunks(kind);
    if (!item->held_chunks.empty() || &StreamOf(kind).queue.front() != item) {
      item->end_pending = true;
    } else if (!item->part.has_value()) {
      EndStreamedSegment(kind, *item);
    }
    Stream& owner = StreamOf(kind);
    if (item->part.has_value() && item->part->hint != 0 &&
        owner.cursor.has_value() && owner.cursor->hint.has_value() &&
        owner.cursor->hint->id == item->part->hint) {
      owner.cursor->hint->received_end =
          owner.cursor->hint->start + static_cast<std::int64_t>(request.bytes);
    }
  }
  item->state = ItemState::kDone;
  CacheCompletedItem(*item);
  const bool reports_to_timing =
      request.request_class == RequestClass::kMedia && deps_.timing != nullptr;
  ReleaseRequest(id, false);
  if (reports_to_timing) {
    HoldMediaSlotForDecision(kind);
  }
  Schedule();
}

void SegmentFetcher::Impl::HandleError(uint64_t id, absl::Status status) {
  assert(sequence_.CalledOnValidSequence());
  FailRequest(id, std::move(status));
}

absl::StatusOr<std::unique_ptr<SegmentFetcher>> SegmentFetcher::Create(
    FetcherDependencies dependencies, const FetchConfig& config) {
  if (absl::Status valid = ValidateFetchConfig(config); !valid.ok()) {
    return valid;
  }
  if (dependencies.transport == nullptr || dependencies.runner == nullptr ||
      dependencies.sink == nullptr || dependencies.policy == nullptr) {
    return absl::InvalidArgumentError(
        "transport, runner, sink and policy are required");
  }
  return std::unique_ptr<SegmentFetcher>(new SegmentFetcher(
      std::make_shared<Impl>(std::move(dependencies), config)));
}

SegmentFetcher::SegmentFetcher(std::shared_ptr<Impl> impl)
    : impl_(std::move(impl)) {}

SegmentFetcher::~SegmentFetcher() = default;

absl::Status SegmentFetcher::SelectTrack(StreamKind kind,
                                         StreamSelection selection,
                                         SwitchMode mode) {
  return impl_->SelectTrack(kind, std::move(selection), mode);
}

absl::Status SegmentFetcher::UpdateTrack(
    StreamKind kind, std::shared_ptr<const manifest::Track> track, bool dynamic,
    std::optional<std::string> base_url,
    std::optional<penumbra::MediaTime> period_end, bool period_closed) {
  return impl_->UpdateTrack(kind, std::move(track), dynamic,
                            std::move(base_url), period_end, period_closed);
}

void SegmentFetcher::ClearTrack(StreamKind kind) { impl_->ClearTrack(kind); }

void SegmentFetcher::SetSuccessor(StreamKind kind,
                                  std::optional<StreamSuccessor> successor) {
  impl_->SetSuccessor(kind, std::move(successor));
}

uint64_t SegmentFetcher::Seek(penumbra::MediaTime position) {
  return impl_->Seek(position);
}

std::optional<uint64_t> SegmentFetcher::RestartStream(
    StreamKind kind, const StreamRestart& restart) {
  return impl_->RestartStream(kind, restart);
}

void SegmentFetcher::OnBufferChanged() { impl_->OnBufferChanged(); }

void SegmentFetcher::SetMediaLoading(bool enabled) {
  impl_->SetMediaLoading(enabled);
}

SegmentFetcher::Hold SegmentFetcher::HoldScheduling() {
  impl_->AddScheduleHold();
  return Hold(impl_);
}

SegmentFetcher::Hold::Hold(std::shared_ptr<Impl> impl)
    : impl_(std::move(impl)) {}

SegmentFetcher::Hold::Hold(Hold&& other) noexcept
    : impl_(std::move(other.impl_)) {}

SegmentFetcher::Hold& SegmentFetcher::Hold::operator=(Hold&& other) noexcept {
  if (this != &other) {
    Release();
    impl_ = std::move(other.impl_);
  }
  return *this;
}

SegmentFetcher::Hold::~Hold() { Release(); }

void SegmentFetcher::Hold::Release() {
  if (impl_ != nullptr) {
    const std::shared_ptr<Impl> impl = std::move(impl_);
    impl->ReleaseScheduleHold();
  }
}

void SegmentFetcher::Retry(StreamKind kind) { impl_->Retry(kind); }

LoaderState SegmentFetcher::State(StreamKind kind) const {
  return impl_->State(kind);
}

std::optional<penumbra::TimeDelta> SegmentFetcher::NextSegmentDuration(
    StreamKind kind) const {
  return impl_->NextSegmentDuration(kind);
}

size_t SegmentFetcher::InFlightRequests() const {
  return impl_->InFlightRequests();
}

size_t SegmentFetcher::InitCacheSize() const { return impl_->InitCacheSize(); }

}
