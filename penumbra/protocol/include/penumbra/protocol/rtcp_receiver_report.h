#ifndef PENUMBRA_PROTOCOL_RTCP_RECEIVER_REPORT_H_
#define PENUMBRA_PROTOCOL_RTCP_RECEIVER_REPORT_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "penumbra/protocol/rtp_packet.h"

namespace penumbra::protocol {

inline constexpr std::size_t kMaxRtcpReportBlocks = 31;
inline constexpr std::size_t kMaxRtcpCnameSize = 255;

struct RtcpReportBlock {
  uint32_t ssrc = 0;
  uint8_t fraction_lost = 0;
  int32_t cumulative_lost = 0;
  uint32_t extended_highest_sequence = 0;
  uint32_t jitter = 0;
  uint32_t last_sender_report = 0;
  uint32_t delay_since_last_sender_report = 0;

  friend bool operator==(const RtcpReportBlock&,
                         const RtcpReportBlock&) = default;
};

class RtpReceptionStatistics {
 public:
  explicit RtpReceptionStatistics(uint32_t clock_rate_hz);

  bool OnPacket(uint32_t ssrc, uint16_t sequence, uint32_t rtp_timestamp,
                int64_t arrival_us);

  void OnSenderReport(const RtcpSenderReport& report, int64_t arrival_us);

  [[nodiscard]] std::optional<RtcpReportBlock> MakeReportBlock(int64_t now_us);

  [[nodiscard]] std::optional<uint32_t> Ssrc() const { return ssrc_; }

 private:
  void Restart(uint32_t ssrc, uint16_t sequence);
  void InitSequence(uint16_t sequence);
  bool UpdateSequence(uint16_t sequence);
  void UpdateJitter(uint32_t rtp_timestamp, int64_t arrival_us);

  uint32_t clock_rate_hz_;
  std::optional<uint32_t> ssrc_;
  uint16_t max_sequence_ = 0;
  uint32_t cycles_ = 0;
  uint32_t base_sequence_ = 0;
  uint32_t bad_sequence_ = 0;
  uint32_t probation_ = 0;
  uint64_t received_ = 0;
  uint64_t expected_prior_ = 0;
  uint64_t received_prior_ = 0;
  bool has_transit_ = false;
  int32_t transit_ = 0;
  double jitter_ = 0;
  std::optional<uint32_t> last_sender_report_;
  int64_t last_sender_report_arrival_us_ = 0;
};

[[nodiscard]] std::vector<uint8_t> SerialiseReceiverReport(
    uint32_t reporter_ssrc, std::span<const RtcpReportBlock> blocks,
    std::string_view cname);

struct RtcpIntervalInputs {
  double session_bandwidth_bps = 0;
  std::size_t members = 2;
  std::size_t senders = 1;
  double average_packet_size_bytes = 0;
  bool initial = false;
};

[[nodiscard]] int64_t RtcpReceiverIntervalUs(const RtcpIntervalInputs& inputs,
                                             double random_unit);

}

#endif
