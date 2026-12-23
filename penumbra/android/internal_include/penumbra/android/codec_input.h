#ifndef PENUMBRA_ANDROID_CODEC_INPUT_H_
#define PENUMBRA_ANDROID_CODEC_INPUT_H_

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::android {

struct CodecInputFormat {
  std::string_view mime;
  std::vector<std::vector<uint8_t>> codec_specific_data;
  std::size_t nal_length_size = 0;
};

absl::StatusOr<CodecInputFormat> DescribeCodecInput(const StreamInfo& info);

absl::Status ConvertCodecInput(const CodecInputFormat& format,
                               std::span<const uint8_t> sample,
                               std::vector<uint8_t>& storage,
                               std::span<const uint8_t>& converted);

std::vector<uint8_t> JoinCodecSpecificData(const CodecInputFormat& format);

}

#endif
