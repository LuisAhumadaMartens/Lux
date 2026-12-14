#ifndef PENUMBRA_PROTOCOL_RTP_TRACK_RECEIVER_H_
#define PENUMBRA_PROTOCOL_RTP_TRACK_RECEIVER_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "penumbra/protocol/clock_recovery.h"
#include "penumbra/protocol/jitter_buffer.h"
#include "penumbra/protocol/rtcp_receiver_report.h"
#include "penumbra/protocol/rtp_depacketiser.h"

namespace penumbra::protocol {

struct ReceivedUnit {
  DepacketisedUnit unit;
  int64_t track_time_us = 0;
  std::optional<int64_t> wall_clock_us;
};

struct TrackReceiverStats {
  uint64_t rtp_packets = 0;
  uint64_t rejected_packets = 0;
  uint64_t rtcp_packets = 0;
  uint64_t sender_reports = 0;
  JitterBufferStats jitter;
  DepacketiserStats depacketiser;
};

class RtpTrackReceiver {
 public:
  RtpTrackReceiver(const RtpPayloadFormat& format, JitterBufferConfig config);

  void OnRtp(std::span<const uint8_t> datagram, int64_t now_us);

  void OnRtcp(std::span<const uint8_t> datagram, int64_t now_us);

  [[nodiscard]] std::vector<ReceivedUnit> Poll(int64_t now_us);

  [[nodiscard]] std::vector<ReceivedUnit> Flush();

  [[nodiscard]] std::optional<int64_t> NextDeadlineUs() const;

  [[nodiscard]] bool Synchronised() const { return clock_.Locked(); }

  [[nodiscard]] TrackReceiverStats Stats() const;

  [[nodiscard]] std::optional<RtcpReportBlock> ReceiverReportBlock(
      int64_t now_us);

 private:
  void Drain(std::vector<JitterRelease> releases,
             std::vector<ReceivedUnit>& out);
  [[nodiscard]] int64_t TrackTimeUs(uint32_t rtp_timestamp);

  RtpPayloadFormat format_;
  JitterBuffer jitter_;
  std::unique_ptr<RtpDepacketiser> depacketiser_;
  RtcpClockRecovery clock_;
  RtpReceptionStatistics reception_;
  uint64_t rtp_packets_ = 0;
  uint64_t rejected_packets_ = 0;
  uint64_t rtcp_packets_ = 0;
  uint64_t sender_reports_ = 0;
  bool has_timestamp_ = false;
  int64_t first_timestamp_ = 0;
  int64_t last_unwrapped_ = 0;
  uint32_t last_timestamp_ = 0;
};

}

#endif
