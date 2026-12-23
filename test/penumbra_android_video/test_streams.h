#ifndef LUX_TEST_PENUMBRA_ANDROID_VIDEO_TEST_STREAMS_H_
#define LUX_TEST_PENUMBRA_ANDROID_VIDEO_TEST_STREAMS_H_

#include <cstdint>
#include <memory>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/codec/avc.h"

namespace penumbra::android {

inline constexpr uint32_t kTrack = 7;
inline constexpr int64_t kFrameUs = 40'000;

inline const std::vector<uint8_t> kSps{0x67, 0x42, 0x00, 0x1e};
inline const std::vector<uint8_t> kPps{0x68, 0xce};

inline StreamInfo H264Info(int32_t width, int32_t height) {
  umbra::codec::AvcConfig config;
  config.profile_idc = 0x42;
  config.level_idc = 0x1e;
  config.nal_length_size = 4;
  config.sps = {kSps};
  config.pps = {kPps};
  auto record = umbra::codec::SerializeAvcC(config);
  EXPECT_TRUE(record.ok()) << record.status();
  StreamInfo info;
  info.track_id = kTrack;
  info.codec = CodecId::kH264;
  info.codec_config = SharedBytes::Adopt(*record);
  info.nal_unit_framing = NalUnitFraming::kLengthPrefixed;
  info.nal_length_size = 4;
  VideoInfo video;
  video.coded_width = width;
  video.coded_height = height;
  info.format = video;
  return info;
}

inline StreamConfig H264Stream() {
  StreamConfig config;
  config.info = H264Info(640, 360);
  config.output_mode = OutputMode::kPunchOut;
  return config;
}

inline EncodedSample Sample(int index, bool key_frame = false) {
  EncodedSample sample;
  sample.track_id = kTrack;
  sample.data =
      SharedBytes::Adopt({0, 0, 0, 2, 0x65, static_cast<uint8_t>(index)});
  sample.pts = {.value = index * kFrameUs, .time_base = kMicrosecondTimeBase};
  sample.dts = sample.pts;
  sample.duration = {.value = kFrameUs, .time_base = kMicrosecondTimeBase};
  sample.key_frame = key_frame;
  return sample;
}

inline std::vector<uint8_t> AnnexBSample(int index) {
  return {0, 0, 0, 1, 0x65, static_cast<uint8_t>(index)};
}

inline std::vector<uint8_t> AnnexBParameterSets() {
  return {0, 0, 0, 1, 0x67, 0x42, 0x00, 0x1e, 0, 0, 0, 1, 0x68, 0xce};
}

}

#endif
