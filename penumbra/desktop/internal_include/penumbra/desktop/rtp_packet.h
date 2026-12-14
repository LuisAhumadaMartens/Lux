#ifndef PENUMBRA_DESKTOP_RTP_PACKET_H_
#define PENUMBRA_DESKTOP_RTP_PACKET_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/time/time.h"

namespace penumbra::desktop {

inline constexpr size_t kTransportPacketBytes = 188;
inline constexpr uint8_t kRtpMpegTransportPayloadType = 33;

struct RtpPacket {
  uint8_t payload_type = 0;
  bool marker = false;
  uint16_t sequence = 0;
  uint32_t timestamp = 0;
  uint32_t ssrc = 0;
  std::span<const uint8_t> payload;
};

[[nodiscard]] absl::StatusOr<RtpPacket> ParseRtpPacket(
    std::span<const uint8_t> datagram);

struct RtpReorderOptions {
  size_t max_held_packets = 32;
  absl::Duration max_wait = absl::Milliseconds(40);
};

struct RtpReorderStatistics {
  uint64_t delivered = 0;
  uint64_t lost = 0;
  uint64_t reordered = 0;
  uint64_t late = 0;
  uint64_t resynchronised = 0;
};

class RtpReorderer {
 public:
  explicit RtpReorderer(RtpReorderOptions options = {});

  void Push(const RtpPacket& packet, absl::Duration now,
            std::vector<uint8_t>& out);
  void Expire(absl::Duration now, std::vector<uint8_t>& out);
  void Reset();

  [[nodiscard]] std::optional<absl::Duration> NextDeadline() const;
  [[nodiscard]] const RtpReorderStatistics& Statistics() const {
    return statistics_;
  }

 private:
  void Deliver(std::span<const uint8_t> payload, std::vector<uint8_t>& out);
  void DrainConsecutive(absl::Duration now, std::vector<uint8_t>& out);
  void SkipToOldestHeld(absl::Duration now, std::vector<uint8_t>& out);

  RtpReorderOptions options_;
  RtpReorderStatistics statistics_;
  bool started_ = false;
  uint64_t next_ = 0;
  absl::Duration gap_since_;
  std::map<uint64_t, std::vector<uint8_t>> held_;
};

}

#endif
