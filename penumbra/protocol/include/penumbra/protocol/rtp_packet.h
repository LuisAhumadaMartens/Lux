#ifndef PENUMBRA_PROTOCOL_RTP_PACKET_H_
#define PENUMBRA_PROTOCOL_RTP_PACKET_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace penumbra::protocol {

inline constexpr std::size_t kRtpFixedHeaderSize = 12;
inline constexpr std::size_t kMaxRtcpReportsPerPacket = 32;

struct RtpPacketView {
  uint8_t payload_type = 0;
  bool marker = false;
  uint16_t sequence = 0;
  uint32_t timestamp = 0;
  uint32_t ssrc = 0;
  std::span<const uint8_t> payload;
};

[[nodiscard]] std::optional<RtpPacketView> ParseRtpPacket(
    std::span<const uint8_t> datagram);

struct RtcpSenderReport {
  uint32_t ssrc = 0;
  uint32_t ntp_seconds = 0;
  uint32_t ntp_fraction = 0;
  uint32_t rtp_timestamp = 0;
  uint32_t packet_count = 0;
  uint32_t octet_count = 0;
};

struct RtcpSummary {
  std::vector<RtcpSenderReport> sender_reports;
  std::size_t packet_count = 0;
  bool truncated = false;
  bool goodbye = false;
};

[[nodiscard]] std::optional<RtcpSummary> ParseRtcpCompound(
    std::span<const uint8_t> datagram);

}

#endif
