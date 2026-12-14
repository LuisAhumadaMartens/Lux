#include "umbra/demux/flv_streams.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <variant>

#include "absl/status/statusor.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/codec/aac.h"
#include "umbra/codec/av1.h"
#include "umbra/codec/avc.h"
#include "umbra/codec/codec_string.h"
#include "umbra/codec/hevc.h"
#include "umbra/codec/reader_util.h"
#include "umbra/codec/video_geometry.h"
#include "umbra/codec/vp9.h"

namespace umbra::demux {
namespace {

constexpr std::array<int32_t, 3> kMpeg1Rates = {44100, 48000, 32000};
constexpr std::array<int32_t, 16> kMpeg1Layer3Bitrates = {
    0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
constexpr std::array<int32_t, 16> kMpeg2Layer3Bitrates = {
    0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0};

penumbra::VideoInfo FallbackInfo(int32_t width, int32_t height) {
  return codec::MakeVideoInfo(width, height, width, height,
                              penumbra::Rational::Of(1, 1),
                              penumbra::ColorSpace{});
}

penumbra::StreamInfo MakeStream(
    uint32_t track_id, const codec::CodecDescription& description,
    std::span<const uint8_t> record,
    std::variant<penumbra::VideoInfo, penumbra::AudioInfo> format) {
  penumbra::StreamInfo stream;
  stream.track_id = track_id;
  stream.codec = codec::CodecIdOf(description);
  stream.codec_string = codec::FormatCodecString(description);
  stream.codec_config = penumbra::SharedBytes::Copy(record);
  if (stream.codec == penumbra::CodecId::kH264 ||
      stream.codec == penumbra::CodecId::kHevc) {
    stream.nal_unit_framing = penumbra::NalUnitFraming::kLengthPrefixed;
  }
  if (stream.codec == penumbra::CodecId::kAac) {
    stream.aac_framing = penumbra::AacFraming::kRaw;
  }
  stream.time_base = penumbra::Rational::Of(1, 1000);
  if (std::holds_alternative<penumbra::VideoInfo>(format)) {
    stream.format = std::get<penumbra::VideoInfo>(format);
  } else {
    stream.format = std::get<penumbra::AudioInfo>(format);
  }
  return stream;
}

absl::StatusOr<penumbra::StreamInfo> BuildAvc(uint32_t track_id,
                                              std::span<const uint8_t> record,
                                              int32_t width, int32_t height) {
  const absl::StatusOr<codec::AvcConfig> parsed = codec::ParseAvcC(record);
  if (!parsed.ok()) {
    return parsed.status();
  }
  const codec::AvcConfig& config = *parsed;
  penumbra::VideoInfo info = FallbackInfo(width, height);
  if (!config.sps.empty()) {
    const absl::StatusOr<codec::H264Sps> sps =
        codec::ParseH264Sps(config.sps.front());
    if (sps.ok()) {
      info = codec::ToVideoInfo(*sps);
    }
  }
  penumbra::StreamInfo stream =
      MakeStream(track_id, codec::ToCodec(config), record, info);
  stream.nal_length_size = config.nal_length_size;
  return stream;
}

absl::StatusOr<penumbra::StreamInfo> BuildHevc(uint32_t track_id,
                                               std::span<const uint8_t> record,
                                               int32_t width, int32_t height) {
  const absl::StatusOr<codec::HevcConfig> parsed = codec::ParseHvcC(record);
  if (!parsed.ok()) {
    return parsed.status();
  }
  const codec::HevcConfig& config = *parsed;
  penumbra::VideoInfo info = FallbackInfo(width, height);
  for (const codec::HevcNalArray& array : config.arrays) {
    if (array.nal_unit_type != codec::kHevcSpsNalType || array.units.empty()) {
      continue;
    }
    const absl::StatusOr<codec::HevcSps> sps =
        codec::ParseHevcSps(array.units.front());
    if (sps.ok()) {
      info = codec::ToVideoInfo(*sps);
    }
    break;
  }
  penumbra::StreamInfo stream =
      MakeStream(track_id, codec::ToCodec(config), record, info);
  stream.nal_length_size = config.nal_length_size;
  return stream;
}

absl::StatusOr<penumbra::StreamInfo> BuildAv1(uint32_t track_id,
                                              std::span<const uint8_t> record,
                                              int32_t width, int32_t height) {
  const absl::StatusOr<codec::Av1Config> parsed = codec::ParseAv1C(record);
  if (!parsed.ok()) {
    return parsed.status();
  }
  const codec::Av1Config& config = *parsed;
  penumbra::VideoInfo info = FallbackInfo(width, height);
  if (config.sequence_header.has_value()) {
    info = codec::ToVideoInfo(*config.sequence_header);
  }
  return MakeStream(track_id, codec::ToCodec(config), record, info);
}

absl::StatusOr<penumbra::StreamInfo> BuildVp9(uint32_t track_id,
                                              std::span<const uint8_t> record,
                                              int32_t width, int32_t height) {
  const absl::StatusOr<codec::Vp9Config> parsed = codec::ParseVpcC(record);
  if (!parsed.ok()) {
    return parsed.status();
  }
  const codec::Vp9Config& config = *parsed;
  penumbra::VideoInfo info = codec::MakeVideoInfo(width, height, width, height,
                                                  penumbra::Rational::Of(1, 1),
                                                  codec::ToColorSpace(config));
  return MakeStream(track_id, codec::ToCodec(config), record, info);
}

}

absl::StatusOr<penumbra::StreamInfo> BuildFlvVideoStream(
    FlvVideoCodec codec, uint32_t track_id, std::span<const uint8_t> record,
    int32_t fallback_width, int32_t fallback_height) {
  switch (codec) {
    case FlvVideoCodec::kAvc:
      return BuildAvc(track_id, record, fallback_width, fallback_height);
    case FlvVideoCodec::kHevc:
      return BuildHevc(track_id, record, fallback_width, fallback_height);
    case FlvVideoCodec::kAv1:
      return BuildAv1(track_id, record, fallback_width, fallback_height);
    case FlvVideoCodec::kVp9:
      return BuildVp9(track_id, record, fallback_width, fallback_height);
    case FlvVideoCodec::kUnsupported:
      break;
  }
  return codec::Unsupported("FLV video codec");
}

absl::StatusOr<FlvAudioStream> BuildFlvAacStream(
    uint32_t track_id, std::span<const uint8_t> audio_specific_config) {
  const absl::StatusOr<codec::AacConfig> parsed =
      codec::ParseAudioSpecificConfig(audio_specific_config);
  if (!parsed.ok()) {
    return parsed.status();
  }
  const codec::AacConfig& config = *parsed;
  if (config.sampling_frequency <= 0) {
    return codec::Corrupt("FLV AAC configuration has no sampling frequency");
  }
  FlvAudioStream result;
  result.info = MakeStream(track_id, codec::ToCodec(config),
                           audio_specific_config, codec::ToAudioInfo(config));
  result.timing_rate = config.sampling_frequency;
  result.frame_samples = config.frame_length_960 ? 960 : 1024;
  return result;
}

std::optional<FlvMp3Frame> ParseFlvMp3Header(std::span<const uint8_t> frame) {
  if (frame.size() < 4) {
    return std::nullopt;
  }
  const uint32_t word = (static_cast<uint32_t>(frame[0]) << 24U) |
                        (static_cast<uint32_t>(frame[1]) << 16U) |
                        (static_cast<uint32_t>(frame[2]) << 8U) | frame[3];
  if ((word & 0xffe00000U) != 0xffe00000U) {
    return std::nullopt;
  }
  const uint32_t version = (word >> 19U) & 3U;
  const uint32_t layer = (word >> 17U) & 3U;
  const uint32_t bitrate_index = (word >> 12U) & 15U;
  const uint32_t rate_index = (word >> 10U) & 3U;
  if (version == 1 || layer != 1 || bitrate_index == 0 || bitrate_index == 15 ||
      rate_index == 3) {
    return std::nullopt;
  }
  int32_t rate = kMpeg1Rates.at(rate_index);
  if (version == 2) {
    rate /= 2;
  } else if (version == 0) {
    rate /= 4;
  }
  const bool mpeg1 = version == 3;
  const int32_t bitrate =
      (mpeg1 ? kMpeg1Layer3Bitrates : kMpeg2Layer3Bitrates).at(bitrate_index);
  if (bitrate == 0) {
    return std::nullopt;
  }
  return FlvMp3Frame{.sample_rate = rate,
                     .samples = mpeg1 ? 1152 : 576,
                     .channels = ((word >> 6U) & 3U) == 3U ? 1 : 2};
}

FlvAudioStream BuildFlvMp3Stream(uint32_t track_id, const FlvMp3Frame& frame) {
  FlvAudioStream result;
  result.info.track_id = track_id;
  result.info.codec = penumbra::CodecId::kMp3;
  result.info.codec_string = "mp3";
  result.info.time_base = penumbra::Rational::Of(1, 1000);
  result.info.format =
      penumbra::AudioInfo{.sample_rate = frame.sample_rate,
                          .channel_count = frame.channels,
                          .channel_mask = frame.channels == 1 ? 4U : 3U,
                          .sample_format = penumbra::SampleFormat::kF32Planar};
  result.timing_rate = frame.sample_rate;
  result.frame_samples = frame.samples;
  return result;
}

std::optional<std::pair<int32_t, int32_t>> ReadVp9KeyframeSize(
    std::span<const uint8_t> frame) {
  codec::BitstreamReader reader(frame, "vp9 frame");
  if (reader.Bits(2) != 2) {
    return std::nullopt;
  }
  const uint32_t profile_low = reader.Bits(1);
  const uint32_t profile_high = reader.Bits(1);
  const uint32_t profile = (profile_high << 1U) | profile_low;
  if (profile == 3) {
    reader.Skip(1);
  }
  if (reader.Flag()) {
    return std::nullopt;
  }
  const bool non_key_frame = reader.Flag();
  reader.Skip(2);
  if (non_key_frame || !reader.Ok()) {
    return std::nullopt;
  }
  if (reader.Bits(24) != 0x498342U) {
    return std::nullopt;
  }
  if (profile >= 2) {
    reader.Skip(1);
  }
  const uint32_t colour_space = reader.Bits(3);
  if (colour_space != 7) {
    reader.Skip(1);
    if (profile == 1 || profile == 3) {
      reader.Skip(3);
    }
  } else if (profile == 1 || profile == 3) {
    reader.Skip(1);
  }
  const auto width = static_cast<int32_t>(reader.Bits(16)) + 1;
  const auto height = static_cast<int32_t>(reader.Bits(16)) + 1;
  if (!reader.Ok()) {
    return std::nullopt;
  }
  return std::make_pair(width, height);
}

}
