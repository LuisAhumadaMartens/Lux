#include "penumbra/desktop/decoder_config.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "penumbra/desktop/decode_errors.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/codec/alac.h"
#include "umbra/codec/av1.h"
#include "umbra/codec/flac.h"
#include "umbra/codec/opus.h"

namespace penumbra::desktop {
namespace {

constexpr std::string_view kOpusHeadMagic = "OpusHead";
constexpr int64_t kLevelDimensionFactor = 8;
constexpr uint8_t kAlacAtomSize = 36;

bool StartsWith(std::span<const uint8_t> bytes, std::string_view prefix) {
  return bytes.size() >= prefix.size() &&
         std::equal(prefix.begin(), prefix.end(), bytes.begin(),
                    [](char expected, uint8_t actual) {
                      return static_cast<uint8_t>(expected) == actual;
                    });
}

void AppendLittleEndian(std::vector<uint8_t>& out, uint32_t value,
                        size_t bytes) {
  for (size_t index = 0; index < bytes; ++index) {
    out.push_back(static_cast<uint8_t>(value >> (8 * index)));
  }
}

absl::StatusOr<std::vector<uint8_t>> OpusHeadFrom(
    std::span<const uint8_t> config) {
  if (StartsWith(config, kOpusHeadMagic)) {
    auto parsed = umbra::codec::ParseOpusHead(config);
    if (!parsed.ok()) {
      return parsed.status();
    }
    return std::vector<uint8_t>(config.begin(), config.end());
  }
  auto parsed = umbra::codec::ParseDOps(config);
  if (!parsed.ok()) {
    return parsed.status();
  }
  const umbra::codec::OpusConfig& opus = *parsed;
  std::vector<uint8_t> head(kOpusHeadMagic.begin(), kOpusHeadMagic.end());
  head.push_back(1);
  head.push_back(opus.channel_count);
  AppendLittleEndian(head, opus.pre_skip, 2);
  AppendLittleEndian(head, opus.input_sample_rate, 4);
  AppendLittleEndian(head, static_cast<uint16_t>(opus.output_gain), 2);
  head.push_back(opus.mapping_family);
  if (opus.mapping_family != 0) {
    head.push_back(opus.stream_count);
    head.push_back(opus.coupled_count);
    head.insert(head.end(), opus.channel_mapping.begin(),
                opus.channel_mapping.end());
  }
  return head;
}

absl::StatusOr<std::vector<uint8_t>> AlacAtomFrom(
    std::span<const uint8_t> config) {
  auto record = umbra::codec::FindAlacSpecificConfig(config);
  if (!record.ok()) {
    return record.status();
  }
  std::vector<uint8_t> atom = {0, 0, 0, kAlacAtomSize, 'a', 'l', 'a', 'c', 0,
                               0, 0, 0};
  atom.insert(atom.end(), record->begin(), record->end());
  return atom;
}

absl::StatusOr<std::vector<uint8_t>> FlacStreamInfoFrom(
    std::span<const uint8_t> config) {
  auto block = umbra::codec::FindFlacStreamInfo(config);
  if (!block.ok()) {
    return block.status();
  }
  return std::vector<uint8_t>(block->begin(), block->end());
}

}

absl::StatusOr<std::vector<uint8_t>> FfmpegExtradata(const StreamInfo& info) {
  const std::span<const uint8_t> config = info.codec_config.span();
  switch (info.codec) {
    case CodecId::kH264:
    case CodecId::kHevc:
    case CodecId::kAac:
      return std::vector<uint8_t>(config.begin(), config.end());
    case CodecId::kOpus:
      if (config.empty()) {
        return CorruptSampleError("an Opus stream without a configuration");
      }
      return OpusHeadFrom(config);
    case CodecId::kFlac:
      if (config.empty()) {
        return CorruptSampleError("a FLAC stream without a configuration");
      }
      return FlacStreamInfoFrom(config);
    case CodecId::kAlac:
      if (config.empty()) {
        return CorruptSampleError("an ALAC stream without a configuration");
      }
      return AlacAtomFrom(config);
    case CodecId::kVp9:
    case CodecId::kVp8:
    case CodecId::kAc3:
    case CodecId::kEac3:
    case CodecId::kMp3:
    case CodecId::kPcm:
      return std::vector<uint8_t>();
    case CodecId::kVorbis:
    case CodecId::kTheora:
      if (config.empty()) {
        return CorruptSampleError("a codec stream without a configuration");
      }
      return std::vector<uint8_t>(config.begin(), config.end());
    case CodecId::kAv1:
      return Av1ConfigObus(info);
    case CodecId::kUnknown:
      break;
  }
  return CodecUnsupportedError("no FFmpeg decoder for this codec");
}

absl::StatusOr<std::vector<uint8_t>> Av1ConfigObus(const StreamInfo& info) {
  if (info.codec != CodecId::kAv1) {
    return CodecUnsupportedError("not an AV1 stream");
  }
  if (info.codec_config.empty()) {
    return std::vector<uint8_t>();
  }
  auto parsed = umbra::codec::ParseAv1C(info.codec_config.span());
  if (!parsed.ok()) {
    return parsed.status();
  }
  return std::move(parsed->config_obus);
}

int64_t MaxVideoDimension(int64_t max_pixels) {
  if (max_pixels < 1) {
    return 0;
  }
  const int64_t bound =
      max_pixels > std::numeric_limits<int64_t>::max() / kLevelDimensionFactor
          ? std::numeric_limits<int64_t>::max()
          : max_pixels * kLevelDimensionFactor;
  auto root = static_cast<int64_t>(std::sqrt(static_cast<double>(bound)));
  while (root > 0 && root > bound / root) {
    --root;
  }
  while (root + 1 <= bound / (root + 1)) {
    ++root;
  }
  return root;
}

bool WithinVideoPictureLimit(int64_t width, int64_t height,
                             int64_t max_pixels) {
  if (width < 1 || height < 1 || max_pixels < 1) {
    return false;
  }
  const int64_t max_dimension = MaxVideoDimension(max_pixels);
  return width <= max_dimension && height <= max_dimension &&
         width <= max_pixels / height;
}

absl::Status CheckVideoPixelLimit(const StreamInfo& info, int64_t max_pixels) {
  const auto* video = std::get_if<VideoInfo>(&info.format);
  if (video == nullptr || video->coded_width <= 0 || video->coded_height <= 0 ||
      WithinVideoPictureLimit(video->coded_width, video->coded_height,
                              max_pixels)) {
    return absl::OkStatus();
  }
  return CodecUnsupportedError(absl::StrCat(
      "the stream declares a ", video->coded_width, " by ", video->coded_height,
      " picture; the decoder accepts at most ", max_pixels,
      " luma samples and ", MaxVideoDimension(max_pixels),
      " in either dimension"));
}

}
