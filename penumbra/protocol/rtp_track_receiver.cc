#include "penumbra/protocol/rtp_track_receiver.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "penumbra/protocol/clock_recovery.h"
#include "penumbra/protocol/jitter_buffer.h"
#include "penumbra/protocol/rtcp_receiver_report.h"
#include "penumbra/protocol/rtp_depacketiser.h"
#include "penumbra/protocol/rtp_packet.h"

namespace penumbra::protocol {
namespace {

constexpr int64_t kMicrosPerSecond = 1000000;

}

RtpTrackReceiver::RtpTrackReceiver(const RtpPayloadFormat& format,
                                   JitterBufferConfig config)
    : format_(format),
      jitter_(config),
      depacketiser_(CreateDepacketiser(format)),
      clock_(format.clock_rate),
      reception_(format.clock_rate) {}

void RtpTrackReceiver::OnRtp(std::span<const uint8_t> datagram,
                             int64_t now_us) {
  const std::optional<RtpPacketView> packet = ParseRtpPacket(datagram);
  if (!packet.has_value() || packet->payload_type != format_.payload_type) {
    ++rejected_packets_;
    return;
  }
  ++rtp_packets_;
  static_cast<void>(reception_.OnPacket(packet->ssrc, packet->sequence,
                                        packet->timestamp, now_us));
  JitterPacket queued;
  queued.sequence = packet->sequence;
  queued.timestamp = packet->timestamp;
  queued.arrival_us = now_us;
  queued.payload.assign(datagram.begin(), datagram.end());
  static_cast<void>(jitter_.Push(std::move(queued)));
}

void RtpTrackReceiver::OnRtcp(std::span<const uint8_t> datagram,
                              int64_t now_us) {
  const std::optional<RtcpSummary> summary = ParseRtcpCompound(datagram);
  if (!summary.has_value()) {
    return;
  }
  ++rtcp_packets_;
  for (const RtcpSenderReport& report : summary->sender_reports) {
    ++sender_reports_;
    static_cast<void>(clock_.ObserveSenderReport(report));
    reception_.OnSenderReport(report, now_us);
  }
}

std::vector<ReceivedUnit> RtpTrackReceiver::Poll(int64_t now_us) {
  std::vector<ReceivedUnit> out;
  Drain(jitter_.Release(now_us), out);
  return out;
}

std::vector<ReceivedUnit> RtpTrackReceiver::Flush() {
  std::vector<ReceivedUnit> out;
  Drain(jitter_.Flush(), out);
  depacketiser_->Flush();
  for (DepacketisedUnit& unit : depacketiser_->TakeUnits()) {
    ReceivedUnit received;
    received.track_time_us = TrackTimeUs(unit.rtp_timestamp);
    received.wall_clock_us = clock_.WallClockUs(unit.rtp_timestamp);
    received.unit = std::move(unit);
    out.push_back(std::move(received));
  }
  return out;
}

std::optional<RtcpReportBlock> RtpTrackReceiver::ReceiverReportBlock(
    int64_t now_us) {
  return reception_.MakeReportBlock(now_us);
}

std::optional<int64_t> RtpTrackReceiver::NextDeadlineUs() const {
  return jitter_.NextDeadlineUs();
}

TrackReceiverStats RtpTrackReceiver::Stats() const {
  TrackReceiverStats stats;
  stats.rtp_packets = rtp_packets_;
  stats.rejected_packets = rejected_packets_;
  stats.rtcp_packets = rtcp_packets_;
  stats.sender_reports = sender_reports_;
  stats.jitter = jitter_.Stats();
  stats.depacketiser = depacketiser_->Stats();
  return stats;
}

void RtpTrackReceiver::Drain(std::vector<JitterRelease> releases,
                             std::vector<ReceivedUnit>& out) {
  for (JitterRelease& release : releases) {
    const std::optional<RtpPacketView> packet =
        ParseRtpPacket(release.packet.payload);
    if (!packet.has_value()) {
      continue;
    }
    depacketiser_->Push(*packet, release.lost_before);
    for (DepacketisedUnit& unit : depacketiser_->TakeUnits()) {
      ReceivedUnit received;
      received.track_time_us = TrackTimeUs(unit.rtp_timestamp);
      received.wall_clock_us = clock_.WallClockUs(unit.rtp_timestamp);
      received.unit = std::move(unit);
      out.push_back(std::move(received));
    }
  }
}

int64_t RtpTrackReceiver::TrackTimeUs(uint32_t rtp_timestamp) {
  if (!has_timestamp_) {
    has_timestamp_ = true;
    first_timestamp_ = rtp_timestamp;
    last_unwrapped_ = rtp_timestamp;
    last_timestamp_ = rtp_timestamp;
  } else {
    const auto delta = static_cast<int32_t>(rtp_timestamp - last_timestamp_);
    last_unwrapped_ += delta;
    last_timestamp_ = rtp_timestamp;
  }
  const int64_t ticks = last_unwrapped_ - first_timestamp_;
  return ticks * kMicrosPerSecond / static_cast<int64_t>(format_.clock_rate);
}

}
