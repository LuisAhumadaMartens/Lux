#include "penumbra/android/codec_input.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/codec/avc.h"
#include "umbra/codec/hevc.h"
#include "umbra/codec/nal_unit.h"

namespace penumbra::android {
namespace {

constexpr uint8_t kConfigurationRecordVersion = 1;

void AppendNalUnit(std::vector<uint8_t>& out, std::span<const uint8_t> unit) {
  out.insert(out.end(), {0, 0, 0, 1});
  out.insert(out.end(), unit.begin(), unit.end());
}

std::vector<uint8_t> AnnexB(const std::vector<std::vector<uint8_t>>& units) {
  std::vector<uint8_t> out;
  for (const auto& unit : units) {
    AppendNalUnit(out, unit);
  }
  return out;
}

bool IsConfigurationRecord(std::span<const uint8_t> config) {
  return !config.empty() && config.front() == kConfigurationRecordVersion;
}

absl::Status DescribeH264(const StreamInfo& info, CodecInputFormat& format) {
  const std::span<const uint8_t> config = info.codec_config.span();
  if (!IsConfigurationRecord(config)) {
    return absl::OkStatus();
  }
  auto record = umbra::codec::ParseAvcC(config);
  if (!record.ok()) {
    return record.status();
  }
  for (const auto* sets : {&record->sps, &record->pps}) {
    if (!sets->empty()) {
      format.codec_specific_data.push_back(AnnexB(*sets));
    }
  }
  if (info.nal_unit_framing != NalUnitFraming::kAnnexB) {
    format.nal_length_size = record->nal_length_size;
  }
  return absl::OkStatus();
}

absl::Status DescribeHevc(const StreamInfo& info, CodecInputFormat& format) {
  const std::span<const uint8_t> config = info.codec_config.span();
  if (!IsConfigurationRecord(config)) {
    return absl::OkStatus();
  }
  auto record = umbra::codec::ParseHvcC(config);
  if (!record.ok()) {
    return record.status();
  }
  std::vector<uint8_t> joined;
  for (const auto& array : record->arrays) {
    for (const auto& unit : array.units) {
      AppendNalUnit(joined, unit);
    }
  }
  if (!joined.empty()) {
    format.codec_specific_data.push_back(std::move(joined));
  }
  if (info.nal_unit_framing != NalUnitFraming::kAnnexB) {
    format.nal_length_size = record->nal_length_size;
  }
  return absl::OkStatus();
}

absl::Status DescribeNalStream(const StreamInfo& info,
                               CodecInputFormat& format) {
  const std::span<const uint8_t> config = info.codec_config.span();
  if (info.nal_unit_framing == NalUnitFraming::kLengthPrefixed) {
    format.nal_length_size = info.nal_length_size;
  }
  if (!config.empty() && !IsConfigurationRecord(config)) {
    format.codec_specific_data.emplace_back(config.begin(), config.end());
  }
  auto status = info.codec == CodecId::kH264 ? DescribeH264(info, format)
                                             : DescribeHevc(info, format);
  if (!status.ok()) {
    return status;
  }
  if (info.nal_unit_framing == NalUnitFraming::kLengthPrefixed &&
      (format.nal_length_size < 1 || format.nal_length_size > 4)) {
    return absl::InvalidArgumentError("invalid NAL length size");
  }
  return absl::OkStatus();
}

}

absl::StatusOr<CodecInputFormat> DescribeCodecInput(const StreamInfo& info) {
  CodecInputFormat format;
  auto status = absl::OkStatus();
  switch (info.codec) {
    case CodecId::kH264:
      format.mime = "video/avc";
      status = DescribeNalStream(info, format);
      break;
    case CodecId::kHevc:
      format.mime = "video/hevc";
      status = DescribeNalStream(info, format);
      break;
    case CodecId::kVp8:
      format.mime = "video/x-vnd.on2.vp8";
      break;
    case CodecId::kVp9:
      format.mime = "video/x-vnd.on2.vp9";
      break;
    case CodecId::kAv1:
      format.mime = "video/av01";
      if (!info.codec_config.empty()) {
        const std::span<const uint8_t> config = info.codec_config.span();
        format.codec_specific_data.emplace_back(config.begin(), config.end());
      }
      break;
    default:
      return absl::UnimplementedError("MediaCodec video does not take " +
                                      std::string(CodecName(info.codec)));
  }
  if (!status.ok()) {
    return status;
  }
  return format;
}

absl::Status ConvertCodecInput(const CodecInputFormat& format,
                               std::span<const uint8_t> sample,
                               std::vector<uint8_t>& storage,
                               std::span<const uint8_t>& converted) {
  if (format.nal_length_size == 0) {
    converted = sample;
    return absl::OkStatus();
  }
  auto annex_b =
      umbra::codec::LengthPrefixedToAnnexB(sample, format.nal_length_size);
  if (!annex_b.ok()) {
    return absl::DataLossError("invalid length-prefixed NAL sample");
  }
  storage = *std::move(annex_b);
  converted = storage;
  return absl::OkStatus();
}

std::vector<uint8_t> JoinCodecSpecificData(const CodecInputFormat& format) {
  std::vector<uint8_t> joined;
  for (const auto& data : format.codec_specific_data) {
    joined.insert(joined.end(), data.begin(), data.end());
  }
  return joined;
}

}
