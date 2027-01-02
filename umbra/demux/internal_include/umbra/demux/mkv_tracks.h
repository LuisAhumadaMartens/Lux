#ifndef UMBRA_DEMUX_MKV_TRACKS_H_
#define UMBRA_DEMUX_MKV_TRACKS_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "absl/status/statusor.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/codec/pcm.h"
#include "umbra/demux/ebml.h"
#include "umbra/demux/mkv_elements.h"

namespace umbra::demux {

struct MkvPcm {
  codec::PcmLayout layout;
  size_t frame_bytes = 0;
};

struct MkvTrackConfig {
  uint64_t number = 0;
  penumbra::StreamInfo stream;
  std::optional<int64_t> default_duration_ns;
  int64_t codec_delay_ticks = 0;
  int64_t seek_pre_roll_micros = 0;
  std::vector<uint8_t> header_strip;
  bool opus = false;
  bool webvtt_block_additions = false;
  uint32_t reorder_depth = 0;
  std::optional<MkvPcm> pcm;
  uint32_t alac_frame_length = 0;
};

[[nodiscard]] bool IsMkvLosslessAudio(const MkvTrack& track);
[[nodiscard]] bool IsMkvMovingPicture(const MkvTrack& track);

[[nodiscard]] absl::StatusOr<std::optional<MkvTrackConfig>> BuildTrackConfig(
    const MkvTrack& track, penumbra::Rational scale_base);

[[nodiscard]] std::optional<int64_t> OpusPacketTicks(EbmlBytes packet);

}

#endif
