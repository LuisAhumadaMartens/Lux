#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "fuzz_target.h"
#include "penumbra/protocol/clock_recovery.h"
#include "penumbra/protocol/jitter_buffer.h"
#include "penumbra/protocol/rtp_packet.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::span<const std::uint8_t> input(data, size);
  static_cast<void>(penumbra::protocol::ParseRtcpCompound(input));
  penumbra::protocol::JitterBufferConfig config;
  config.reorder_window_us = 50000;
  config.max_packets = 32;
  config.resynchronise_distance = 3000;
  penumbra::protocol::JitterBuffer buffer(config);
  penumbra::protocol::RtcpClockRecovery clock(90000);
  std::int64_t now_us = 0;
  std::size_t offset = 0;
  while (offset < input.size()) {
    const std::size_t length = std::min<std::size_t>(
        input[offset] + std::size_t{1}, input.size() - offset - 1);
    const std::span<const std::uint8_t> datagram =
        input.subspan(offset + 1, length);
    offset += length + 1;
    now_us += 5000;
    const auto packet = penumbra::protocol::ParseRtpPacket(datagram);
    if (packet.has_value()) {
      penumbra::protocol::JitterPacket queued;
      queued.sequence = packet->sequence;
      queued.timestamp = packet->timestamp;
      queued.arrival_us = now_us;
      queued.payload.assign(packet->payload.begin(), packet->payload.end());
      static_cast<void>(buffer.Push(std::move(queued)));
    }
    static_cast<void>(buffer.Release(now_us));
    const auto summary = penumbra::protocol::ParseRtcpCompound(datagram);
    if (summary.has_value()) {
      for (const auto& report : summary->sender_reports) {
        static_cast<void>(clock.ObserveSenderReport(report));
        static_cast<void>(clock.MediaTimeUs(report.rtp_timestamp));
      }
    }
  }
  static_cast<void>(buffer.Flush());
  return 0;
}
