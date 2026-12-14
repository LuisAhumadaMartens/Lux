#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>

#include "fuzz_target.h"
#include "penumbra/protocol/rtp_depacketiser.h"
#include "penumbra/protocol/rtp_packet.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  if (size < 2) {
    return 0;
  }
  const std::span<const std::uint8_t> input(data, size);
  penumbra::protocol::RtpPayloadFormat format;
  format.codec = static_cast<penumbra::protocol::PayloadCodec>(input[0] % 4);
  format.aac.size_length = 13;
  format.aac.index_length = 3;
  format.aac.index_delta_length = 3;
  auto depacketiser = penumbra::protocol::CreateDepacketiser(format);
  std::size_t offset = 1;
  std::uint32_t timestamp = 0;
  while (offset < input.size()) {
    const std::size_t length = std::min<std::size_t>(
        input[offset] + std::size_t{1}, input.size() - offset - 1);
    const std::span<const std::uint8_t> payload =
        input.subspan(offset + 1, length);
    const std::uint8_t flags = input[offset];
    offset += length + 1;
    penumbra::protocol::RtpPacketView packet;
    packet.payload = payload;
    packet.marker = (flags & 0x80) != 0;
    timestamp += (flags & 0x40) != 0 ? 3000 : 0;
    packet.timestamp = timestamp;
    depacketiser->Push(packet, (flags & 0x20) != 0 ? 1 : 0);
    static_cast<void>(depacketiser->TakeUnits());
  }
  depacketiser->Flush();
  static_cast<void>(depacketiser->TakeUnits());
  return 0;
}
