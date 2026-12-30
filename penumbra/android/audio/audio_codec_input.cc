#include "penumbra/android/audio_codec_input.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/android/audio_platform.h"
#include "penumbra/android/pcm_audio_codec.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/codec/alac.h"
#include "umbra/codec/flac.h"
#include "umbra/codec/opus.h"

namespace penumbra::android {
namespace {

constexpr std::string_view kOpusHeadMagic = "OpusHead";
constexpr std::string_view kFlacMarker = "fLaC";
constexpr std::array<uint8_t, 4> kLastStreamInfoHeader = {
    0x80, 0x00, 0x00, static_cast<uint8_t>(umbra::codec::kFlacStreamInfoSize)};
constexpr uint64_t kOpusClockRate = 48'000;
constexpr uint64_t kNanosecondsPerSecond = 1'000'000'000;
constexpr uint64_t kOpusSeekPreRollNanoseconds = 80'000'000;
constexpr uint32_t kAndroidMaskShift = 2;
constexpr uint32_t kSpeakerBits = 11;

bool StartsWith(std::span<const uint8_t> data, std::string_view prefix) {
  if (data.size() < prefix.size()) {
    return false;
  }
  for (size_t index = 0; index < prefix.size(); ++index) {
    if (data[index] != static_cast<uint8_t>(prefix[index])) {
      return false;
    }
  }
  return true;
}

void AppendLittleEndian(std::vector<uint8_t>& out, uint64_t value,
                        size_t bytes) {
  for (size_t index = 0; index < bytes; ++index) {
    out.push_back(static_cast<uint8_t>(value >> (8 * index)));
  }
}

std::vector<uint8_t> LittleEndian64(uint64_t value) {
  std::vector<uint8_t> out;
  AppendLittleEndian(out, value, sizeof(value));
  return out;
}

absl::StatusOr<std::vector<std::vector<uint8_t>>> OpusData(
    std::span<const uint8_t> config) {
  const bool is_head = StartsWith(config, kOpusHeadMagic);
  const auto parsed = is_head ? umbra::codec::ParseOpusHead(config)
                              : umbra::codec::ParseDOps(config);
  if (!parsed.ok()) {
    return parsed.status();
  }
  std::vector<uint8_t> head;
  if (is_head) {
    head.assign(config.begin(), config.end());
  } else {
    head.assign(kOpusHeadMagic.begin(), kOpusHeadMagic.end());
    head.push_back(1);
    head.push_back(parsed->channel_count);
    AppendLittleEndian(head, parsed->pre_skip, 2);
    AppendLittleEndian(head, parsed->input_sample_rate, 4);
    AppendLittleEndian(head, static_cast<uint16_t>(parsed->output_gain), 2);
    head.push_back(parsed->mapping_family);
    if (parsed->mapping_family != 0) {
      head.push_back(parsed->stream_count);
      head.push_back(parsed->coupled_count);
      head.insert(head.end(), parsed->channel_mapping.begin(),
                  parsed->channel_mapping.end());
    }
  }
  const uint64_t delay =
      parsed->pre_skip * kNanosecondsPerSecond / kOpusClockRate;
  return std::vector<std::vector<uint8_t>>{
      std::move(head), LittleEndian64(delay),
      LittleEndian64(kOpusSeekPreRollNanoseconds)};
}

absl::StatusOr<std::vector<std::vector<uint8_t>>> FlacData(
    std::span<const uint8_t> config) {
  const auto stream_info = umbra::codec::FindFlacStreamInfo(config);
  if (!stream_info.ok()) {
    return stream_info.status();
  }
  std::vector<uint8_t> data(kFlacMarker.begin(), kFlacMarker.end());
  data.insert(data.end(), kLastStreamInfoHeader.begin(),
              kLastStreamInfoHeader.end());
  data.insert(data.end(), stream_info->begin(), stream_info->end());
  return std::vector<std::vector<uint8_t>>{std::move(data)};
}

absl::StatusOr<std::vector<std::vector<uint8_t>>> AlacData(
    std::span<const uint8_t> config) {
  const auto record = umbra::codec::FindAlacSpecificConfig(config);
  if (!record.ok()) {
    return record.status();
  }
  if (const auto parsed = umbra::codec::ParseAlacSpecificConfig(*record);
      !parsed.ok()) {
    return parsed.status();
  }
  return std::vector<std::vector<uint8_t>>{
      std::vector<uint8_t>(record->begin(), record->end())};
}

}

absl::StatusOr<AudioCodecSetup> DescribeAudioInput(const StreamInfo& info) {
  const auto* audio = std::get_if<AudioInfo>(&info.format);
  if (audio == nullptr) {
    return absl::InvalidArgumentError("not an audio stream");
  }
  if (audio->sample_rate <= 0 || audio->channel_count <= 0) {
    return absl::InvalidArgumentError(
        "an audio stream needs a sample rate and a channel count");
  }
  AudioCodecSetup setup;
  setup.sample_rate = audio->sample_rate;
  setup.channel_count = audio->channel_count;
  const std::span<const uint8_t> config = info.codec_config.span();
  switch (info.codec) {
    case CodecId::kAac:
      setup.mime = "audio/mp4a-latm";
      setup.adts = info.aac_framing == AacFraming::kAdts;
      if (!config.empty()) {
        setup.codec_specific_data.emplace_back(config.begin(), config.end());
      } else if (!setup.adts) {
        return absl::DataLossError("raw AAC without an AudioSpecificConfig");
      }
      return setup;
    case CodecId::kOpus: {
      setup.mime = "audio/opus";
      auto data = OpusData(config);
      if (!data.ok()) {
        return data.status();
      }
      setup.codec_specific_data = *std::move(data);
      return setup;
    }
    case CodecId::kFlac: {
      setup.mime = "audio/flac";
      auto data = FlacData(config);
      if (!data.ok()) {
        return data.status();
      }
      setup.codec_specific_data = *std::move(data);
      return setup;
    }
    case CodecId::kAlac: {
      setup.mime = "audio/alac";
      auto data = AlacData(config);
      if (!data.ok()) {
        return data.status();
      }
      setup.codec_specific_data = *std::move(data);
      return setup;
    }
    case CodecId::kPcm:
      if (!IsInterleavedPcm(audio->sample_format)) {
        return absl::UnimplementedError("PCM needs an interleaved format");
      }
      setup.mime = kPcmMimeType;
      setup.sample_format = audio->sample_format;
      if ((audio->channel_mask >> kSpeakerBits) == 0) {
        setup.channel_mask = static_cast<uint32_t>(audio->channel_mask)
                             << kAndroidMaskShift;
      }
      return setup;
    case CodecId::kMp3:
      setup.mime = "audio/mpeg";
      return setup;
    case CodecId::kAc3:
      setup.mime = "audio/ac3";
      return setup;
    case CodecId::kEac3:
      setup.mime = "audio/eac3";
      return setup;
    default:
      return absl::UnimplementedError("no MediaCodec audio path for the codec");
  }
}

}
