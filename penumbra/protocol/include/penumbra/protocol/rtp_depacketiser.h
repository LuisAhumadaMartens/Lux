#ifndef PENUMBRA_PROTOCOL_RTP_DEPACKETISER_H_
#define PENUMBRA_PROTOCOL_RTP_DEPACKETISER_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "penumbra/protocol/rtp_packet.h"
#include "penumbra/protocol/sdp.h"

namespace penumbra::protocol {

inline constexpr std::size_t kMaxDepacketisedUnitBytes = 16'777'216;
inline constexpr uint32_t kAacSamplesPerFrame = 1024;

enum class PayloadCodec {
  kH264,
  kH265,
  kAac,
  kMpegTs,
};

struct AacRtpParameters {
  uint32_t size_length = 13;
  uint32_t index_length = 3;
  uint32_t index_delta_length = 3;
  uint32_t samples_per_frame = kAacSamplesPerFrame;
};

struct RtpPayloadFormat {
  PayloadCodec codec = PayloadCodec::kH264;
  uint8_t payload_type = 0;
  uint32_t clock_rate = 90000;
  uint32_t channels = 0;
  std::vector<std::vector<uint8_t>> parameter_sets;
  std::vector<uint8_t> audio_config;
  AacRtpParameters aac;
  uint32_t h264_packetisation_mode = 0;
};

[[nodiscard]] std::optional<RtpPayloadFormat> DescribeRtpPayload(
    const SdpMedia& media, uint8_t payload_type);

struct DepacketisedUnit {
  std::vector<std::vector<uint8_t>> parts;
  uint32_t rtp_timestamp = 0;
  bool key_frame = false;
  bool discontinuity = false;
  bool damaged = false;
};

struct DepacketiserStats {
  uint64_t packets = 0;
  uint64_t units = 0;
  uint64_t dropped_packets = 0;
  uint64_t damaged_units = 0;
  uint64_t unsupported_packets = 0;
};

class RtpDepacketiser {
 public:
  virtual ~RtpDepacketiser() = default;

  virtual void Push(const RtpPacketView& packet, uint32_t lost_before) = 0;

  virtual void Flush() = 0;

  [[nodiscard]] std::vector<DepacketisedUnit> TakeUnits();

  [[nodiscard]] const DepacketiserStats& Stats() const { return stats_; }

 protected:
  void Emit(DepacketisedUnit unit);

  DepacketiserStats stats_;

 private:
  std::vector<DepacketisedUnit> ready_;
};

[[nodiscard]] std::unique_ptr<RtpDepacketiser> CreateDepacketiser(
    const RtpPayloadFormat& format);

}

#endif
