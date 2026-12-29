#include "penumbra/apple/capability_provider.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/interface/decoder_types.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::apple {
namespace {

constexpr size_t kMaxCachedQueries = 512;
constexpr int64_t kSoftwareSmoothLumaSamplesPerSecond = 1920LL * 1080LL * 60LL;
constexpr double kAssumedFrameRate = 60.0;

constexpr std::array<std::string_view, 16> kContainerTypes = {{
    "video/mp4",
    "audio/mp4",
    "video/webm",
    "audio/webm",
    "video/mp2t",
    "video/x-matroska",
    "audio/x-matroska",
    "video/matroska",
    "audio/matroska",
    "audio/mpeg",
    "audio/mp3",
    "audio/flac",
    "audio/ogg",
    "audio/aac",
    "audio/x-flac",
    "application/mp4",
}};

struct HardwareLimit {
  CodecId codec;
  int max_level;
  bool hardware_only;
};

constexpr std::array<HardwareLimit, 4> kVideoLimits = {{
    {.codec = CodecId::kH264, .max_level = 52, .hardware_only = false},
    {.codec = CodecId::kHevc, .max_level = 186, .hardware_only = false},
    {.codec = CodecId::kVp9, .max_level = 62, .hardware_only = true},
    {.codec = CodecId::kAv1, .max_level = 23, .hardware_only = true},
}};

bool ProfileAccepted(CodecId codec, int profile) {
  switch (codec) {
    case CodecId::kH264:
      return profile == 66 || profile == 77 || profile == 100;
    case CodecId::kHevc:
      return profile == 1 || profile == 2;
    case CodecId::kVp9:
      return profile == 0 || profile == 2;
    case CodecId::kAv1:
      return profile == 0;
    default:
      return false;
  }
}

constexpr std::array<CodecId, 8> kAudioCodecs = {
    CodecId::kAac,  CodecId::kMp3,  CodecId::kAc3, CodecId::kEac3,
    CodecId::kFlac, CodecId::kOpus, CodecId::kPcm, CodecId::kAlac,
};

struct ParsedCodec {
  CodecId codec = CodecId::kUnknown;
  int profile = -1;
  int level = -1;
};

std::optional<int> ParseInt(std::string_view text, int base) {
  if (text.empty() || text.size() > 6) {
    return std::nullopt;
  }
  int value = 0;
  for (const char c : text) {
    int digit = -1;
    if (c >= '0' && c <= '9') {
      digit = c - '0';
    } else if (c >= 'a' && c <= 'f') {
      digit = c - 'a' + 10;
    } else if (c >= 'A' && c <= 'F') {
      digit = c - 'A' + 10;
    }
    if (digit < 0 || digit >= base) {
      return std::nullopt;
    }
    value = (value * base) + digit;
  }
  return value;
}

std::vector<std::string_view> SplitDots(std::string_view text) {
  std::vector<std::string_view> parts;
  size_t start = 0;
  while (true) {
    const size_t dot = text.find('.', start);
    if (dot == std::string_view::npos) {
      parts.push_back(text.substr(start));
      return parts;
    }
    parts.push_back(text.substr(start, dot - start));
    start = dot + 1;
  }
}

std::optional<ParsedCodec> ParseAvc(
    const std::vector<std::string_view>& parts) {
  if (parts.size() != 2 || parts[1].size() != 6) {
    return std::nullopt;
  }
  const auto profile = ParseInt(parts[1].substr(0, 2), 16);
  const auto constraints = ParseInt(parts[1].substr(2, 2), 16);
  const auto level = ParseInt(parts[1].substr(4, 2), 16);
  if (!profile || !constraints || !level) {
    return std::nullopt;
  }
  return ParsedCodec{
      .codec = CodecId::kH264, .profile = *profile, .level = *level};
}

std::optional<ParsedCodec> ParseHevc(
    const std::vector<std::string_view>& parts) {
  if (parts.size() < 4) {
    return std::nullopt;
  }
  std::string_view profile = parts[1];
  if (!profile.empty() && profile.front() >= 'A' && profile.front() <= 'C') {
    profile.remove_prefix(1);
  }
  const std::string_view tier_level = parts[3];
  if (tier_level.size() < 2 ||
      (tier_level.front() != 'L' && tier_level.front() != 'H')) {
    return std::nullopt;
  }
  const auto idc = ParseInt(profile, 10);
  const auto level = ParseInt(tier_level.substr(1), 10);
  if (!idc || !level) {
    return std::nullopt;
  }
  return ParsedCodec{.codec = CodecId::kHevc, .profile = *idc, .level = *level};
}

std::optional<ParsedCodec> ParseVp9(
    const std::vector<std::string_view>& parts) {
  if (parts.size() < 3) {
    return std::nullopt;
  }
  const auto profile = ParseInt(parts[1], 10);
  const auto level = ParseInt(parts[2], 10);
  if (!profile || !level) {
    return std::nullopt;
  }
  return ParsedCodec{
      .codec = CodecId::kVp9, .profile = *profile, .level = *level};
}

std::optional<ParsedCodec> ParseAv1(
    const std::vector<std::string_view>& parts) {
  if (parts.size() < 4 || parts[2].size() < 2) {
    return std::nullopt;
  }
  const auto profile = ParseInt(parts[1], 10);
  const auto level = ParseInt(parts[2].substr(0, parts[2].size() - 1), 10);
  if (!profile || !level) {
    return std::nullopt;
  }
  return ParsedCodec{
      .codec = CodecId::kAv1, .profile = *profile, .level = *level};
}

std::optional<ParsedCodec> ParseVideoCodecString(std::string_view text) {
  const std::vector<std::string_view> parts = SplitDots(text);
  const std::string_view family = parts.front();
  if (family == "avc1" || family == "avc3") {
    return ParseAvc(parts);
  }
  if (family == "hvc1" || family == "hev1") {
    return ParseHevc(parts);
  }
  if (family == "dvh1" || family == "dvhe") {
    return ParsedCodec{.codec = CodecId::kHevc, .profile = -1, .level = -1};
  }
  if (family == "vp09") {
    return ParseVp9(parts);
  }
  if (family == "av01") {
    return ParseAv1(parts);
  }
  return std::nullopt;
}

std::string ContainerOf(std::string_view mime_type) {
  std::string base(mime_type.substr(0, mime_type.find(';')));
  const auto first = base.find_first_not_of(" \t");
  const auto last = base.find_last_not_of(" \t");
  base = first == std::string::npos ? "" : base.substr(first, last - first + 1);
  std::ranges::transform(base, base.begin(), [](char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
  });
  return base;
}

bool KnownContainer(const std::string& container) {
  return container.empty() ||
         std::ranges::find(kContainerTypes, container) != kContainerTypes.end();
}

std::string CacheKey(const CapabilityRequest& request) {
  const StreamInfo& stream = request.stream;
  std::string key = request.mime_type;
  key += '|';
  key += stream.codec_string;
  key += '|';
  key += std::to_string(static_cast<int>(stream.codec));
  key += '|';
  key += request.key_system;
  key += '|';
  key += request.hdr_format;
  key += '|';
  key += std::to_string(request.bitrate);
  key += '|';
  key += request.encryption_scheme.has_value() ? "1" : "0";
  key += '|';
  key += std::to_string(stream.codec_config.size());
  if (const auto* video = std::get_if<VideoInfo>(&stream.format)) {
    key += "|v";
    key += std::to_string(video->coded_width);
    key += 'x';
    key += std::to_string(video->coded_height);
    key += 'x';
    key += std::to_string(video->display_width);
    key += 'x';
    key += std::to_string(video->display_height);
    key += '@';
    key += video->frame_rate.ToString();
  } else if (const auto* audio = std::get_if<AudioInfo>(&stream.format)) {
    key += "|a";
    key += std::to_string(audio->channel_count);
  } else {
    key += "|t";
  }
  return key;
}

absl::Status Validate(const CapabilityRequest& request) {
  if (request.bitrate < 0) {
    return absl::InvalidArgumentError("bitrate must not be negative");
  }
  if (const auto* video = std::get_if<VideoInfo>(&request.stream.format)) {
    if (video->coded_width < 0 || video->coded_height < 0 ||
        video->display_width < 0 || video->display_height < 0) {
      return absl::InvalidArgumentError("video size must not be negative");
    }
    if (video->frame_rate.numerator() < 0) {
      return absl::InvalidArgumentError("frame rate must not be negative");
    }
  }
  return absl::OkStatus();
}

int64_t Width(const VideoInfo& video) {
  return video.coded_width > 0 ? video.coded_width : video.display_width;
}

int64_t Height(const VideoInfo& video) {
  return video.coded_height > 0 ? video.coded_height : video.display_height;
}

bool IsSmooth(const VideoInfo& video) {
  const int64_t width = Width(video);
  const int64_t height = Height(video);
  if (width <= 0 || height <= 0) {
    return false;
  }
  double frame_rate = kAssumedFrameRate;
  if (video.frame_rate.is_positive()) {
    frame_rate = static_cast<double>(video.frame_rate.numerator()) /
                 static_cast<double>(video.frame_rate.denominator());
  }
  const double rate = static_cast<double>(width * height) * frame_rate;
  return rate <= static_cast<double>(kSoftwareSmoothLumaSamplesPerSecond);
}

const HardwareLimit* FindLimit(CodecId codec) {
  for (const HardwareLimit& limit : kVideoLimits) {
    if (limit.codec == codec) {
      return &limit;
    }
  }
  return nullptr;
}

bool WithinLimit(const HardwareLimit& limit, const ParsedCodec& parsed) {
  if (parsed.profile != -1 && !ProfileAccepted(limit.codec, parsed.profile)) {
    return false;
  }
  return parsed.level == -1 || parsed.level <= limit.max_level;
}

struct SystemDecode {
  bool available = false;
  bool hardware = false;
};

SystemDecode ProbeSystem(const PlatformProbe& probe, const StreamInfo& stream,
                         const HardwareLimit& limit,
                         const ParsedCodec& parsed) {
  bool hardware = probe.IsHardwareDecodeSupported(parsed.codec);
  switch (probe.ProbeDecodeSession(stream)) {
    case DecodeSessionKind::kNone:
      return {};
    case DecodeSessionKind::kSoftware:
      hardware = false;
      break;
    case DecodeSessionKind::kHardware:
      hardware = true;
      break;
    case DecodeSessionKind::kUnknown:
      if (!WithinLimit(limit, parsed)) {
        return {};
      }
      break;
  }
  if (limit.hardware_only && !hardware) {
    return {};
  }
  return {.available = true, .hardware = hardware};
}

std::optional<ParsedCodec> CodecOf(const StreamInfo& stream) {
  ParsedCodec parsed{.codec = stream.codec};
  if (!stream.codec_string.empty()) {
    const auto from_string = ParseVideoCodecString(stream.codec_string);
    if (!from_string.has_value() || (stream.codec != CodecId::kUnknown &&
                                     stream.codec != from_string->codec)) {
      return std::nullopt;
    }
    parsed = *from_string;
  }
  return parsed;
}

enum class HdrKind { kNone, kPq, kHlg, kDolbyVision, kUnknown };

HdrKind ClassifyHdr(std::string_view format) {
  if (format.empty()) {
    return HdrKind::kNone;
  }
  if (format == "pq" || format == "smpteSt2084" || format == "hdr10") {
    return HdrKind::kPq;
  }
  if (format == "hlg" || format == "arib-std-b67") {
    return HdrKind::kHlg;
  }
  if (format == "dolby-vision") {
    return HdrKind::kDolbyVision;
  }
  return HdrKind::kUnknown;
}

bool HdrCodecAccepted(HdrKind kind, CodecId codec) {
  switch (kind) {
    case HdrKind::kPq:
    case HdrKind::kHlg:
      return codec == CodecId::kHevc || codec == CodecId::kAv1 ||
             codec == CodecId::kVp9;
    case HdrKind::kDolbyVision:
      return codec == CodecId::kHevc;
    case HdrKind::kNone:
      return true;
    case HdrKind::kUnknown:
      return false;
  }
  return false;
}

}

AppleCapabilityProvider::AppleCapabilityProvider(
    std::shared_ptr<const PlatformProbe> probe,
    std::vector<CodecId> software_video_codecs)
    : probe_(std::move(probe)),
      software_video_codecs_(std::move(software_video_codecs)) {}

bool AppleCapabilityProvider::DecodesInSoftware(CodecId codec) const {
  return std::ranges::find(software_video_codecs_, codec) !=
         software_video_codecs_.end();
}

VideoDecodePath AppleCapabilityProvider::SelectVideoPath(
    const StreamInfo& stream, HardwarePreference preference) const {
  const std::optional<ParsedCodec> parsed = CodecOf(stream);
  if (!parsed.has_value()) {
    return VideoDecodePath::kNone;
  }
  const HardwareLimit* limit = FindLimit(parsed->codec);
  if (limit == nullptr) {
    return VideoDecodePath::kNone;
  }
  const bool software =
      DecodesInSoftware(parsed->codec) && WithinLimit(*limit, *parsed);
  if (software && preference == HardwarePreference::kNever) {
    return VideoDecodePath::kSoftware;
  }
  StreamInfo candidate = stream;
  candidate.codec = parsed->codec;
  if (ProbeSystem(*probe_, candidate, *limit, *parsed).available) {
    return VideoDecodePath::kSystem;
  }
  return software ? VideoDecodePath::kSoftware : VideoDecodePath::kNone;
}

absl::StatusOr<DecodingCapability> AppleCapabilityProvider::QueryDecoding(
    const CapabilityRequest& request) const {
  if (absl::Status status = Validate(request); !status.ok()) {
    return status;
  }
  const std::string key = CacheKey(request);
  const std::scoped_lock lock(mutex_);
  DropStaleAnswers();
  const auto found = cache_.find(key);
  if (found != cache_.end()) {
    return found->second;
  }
  absl::StatusOr<DecodingCapability> result = Evaluate(request);
  if (!result.ok()) {
    return result;
  }
  if (cache_.size() >= kMaxCachedQueries) {
    cache_.clear();
  }
  cache_.emplace(key, *result);
  return result;
}

absl::StatusOr<DecodingCapability> AppleCapabilityProvider::Evaluate(
    const CapabilityRequest& request) const {
  const DecodingCapability unsupported;
  const StreamInfo& stream = request.stream;
  const HdrKind hdr = ClassifyHdr(request.hdr_format);
  if (!KnownContainer(ContainerOf(request.mime_type)) ||
      !request.key_system.empty() || request.encryption_scheme.has_value() ||
      hdr == HdrKind::kUnknown || stream.type() == StreamType::kText) {
    return unsupported;
  }
  if (stream.type() == StreamType::kVideo) {
    return EvaluateVideo(request);
  }
  if (hdr != HdrKind::kNone ||
      std::ranges::find(kAudioCodecs, stream.codec) == kAudioCodecs.end()) {
    return unsupported;
  }
  DecodingCapability capability;
  capability.supported = true;
  capability.smooth = true;
  capability.power_efficient = true;
  capability.preferred_output_mode = OutputMode::kTexture;
  capability.output_modes.texture = true;
  capability.accepts_fragments = false;
  return capability;
}

absl::StatusOr<DecodingCapability> AppleCapabilityProvider::EvaluateVideo(
    const CapabilityRequest& request) const {
  const DecodingCapability unsupported;
  const StreamInfo& stream = request.stream;
  const std::optional<ParsedCodec> codec = CodecOf(stream);
  if (!codec.has_value()) {
    return unsupported;
  }
  const ParsedCodec parsed = *codec;
  const HardwareLimit* limit = FindLimit(parsed.codec);
  if (limit == nullptr) {
    return unsupported;
  }
  const HdrKind hdr = ClassifyHdr(request.hdr_format);
  if (!HdrCodecAccepted(hdr, parsed.codec) ||
      (hdr != HdrKind::kNone && !probe_->EligibleForHdrPlayback())) {
    return unsupported;
  }
  StreamInfo candidate = stream;
  candidate.codec = parsed.codec;
  const SystemDecode system = ProbeSystem(*probe_, candidate, *limit, parsed);
  if (!system.available &&
      (!DecodesInSoftware(parsed.codec) || !WithinLimit(*limit, parsed))) {
    return unsupported;
  }
  const bool hardware = system.available && system.hardware;
  const auto* video = std::get_if<VideoInfo>(&stream.format);
  DecodingCapability capability;
  capability.supported = true;
  capability.smooth = hardware || (video != nullptr && IsSmooth(*video));
  capability.power_efficient = hardware;
  capability.preferred_output_mode = OutputMode::kTexture;
  capability.output_modes.texture = true;
  capability.accepts_fragments = false;
  return capability;
}

absl::StatusOr<bool> AppleCapabilityProvider::CanChangeType(
    const StreamConfig& from, const StreamConfig& to) const {
  const bool nal_video = (from.info.codec == CodecId::kH264 ||
                          from.info.codec == CodecId::kHevc) &&
                         from.info.type() == StreamType::kVideo;
  const bool aac_audio = from.info.codec == CodecId::kAac &&
                         from.info.type() == StreamType::kAudio &&
                         from.info.aac_framing == to.info.aac_framing &&
                         !from.info.codec_config.empty() &&
                         std::ranges::equal(from.info.codec_config.span(),
                                            to.info.codec_config.span());
  if ((!nal_video && !aac_audio) || from.info.track_id != to.info.track_id ||
      from.info.codec != to.info.codec || from.info.type() != to.info.type() ||
      from.encryption_scheme != to.encryption_scheme ||
      from.output_mode != OutputMode::kTexture ||
      to.output_mode != OutputMode::kTexture) {
    return false;
  }
  CapabilityRequest request;
  request.stream = to.info;
  request.encryption_scheme = to.encryption_scheme;
  absl::StatusOr<DecodingCapability> capability = QueryDecoding(request);
  if (!capability.ok()) {
    return capability.status();
  }
  return capability->supported;
}

OutputCapabilities AppleCapabilityProvider::QueryOutput() const {
  const std::scoped_lock lock(mutex_);
  DropStaleAnswers();
  if (!output_.has_value()) {
    output_ = OutputCapabilities{
        .maximum_output_channels = probe_->MaximumOutputChannels(),
        .hdr_eligible = probe_->EligibleForHdrPlayback()};
  }
  return *output_;
}

void AppleCapabilityProvider::Invalidate() { ++invalidations_; }

void AppleCapabilityProvider::DropStaleAnswers() const {
  const uint64_t invalidations = invalidations_.load();
  if (invalidations == dropped_invalidations_) {
    return;
  }
  dropped_invalidations_ = invalidations;
  cache_.clear();
  output_.reset();
}

}
