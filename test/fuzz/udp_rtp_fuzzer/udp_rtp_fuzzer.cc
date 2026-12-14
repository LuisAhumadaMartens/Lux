#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <string_view>
#include <vector>

#include "absl/time/time.h"
#include "penumbra/desktop/rtp_packet.h"
#include "penumbra/desktop/udp_byte_stream_provider.h"

namespace {

void FuzzUrl(std::string_view text) {
  const auto endpoint = penumbra::desktop::ParseUdpUrl(
      text, penumbra::desktop::UdpProviderOptions());
  if (!endpoint.ok()) {
    return;
  }
  if (endpoint->port == 0 ||
      endpoint->receive_buffer_bytes <
          penumbra::desktop::kMinUdpReceiveBufferBytes ||
      endpoint->receive_buffer_bytes >
          penumbra::desktop::kMaxUdpReceiveBufferBytes) {
    std::abort();
  }
}

void FuzzRtp(std::span<const uint8_t> input) {
  penumbra::desktop::RtpReorderer reorderer;
  std::vector<uint8_t> out;
  size_t accepted_bytes = 0;
  absl::Duration now = absl::ZeroDuration();
  size_t offset = 0;
  while (offset < input.size()) {
    const size_t length =
        std::min<size_t>(input[offset] + 12, input.size() - offset - 1);
    const std::span<const uint8_t> datagram = input.subspan(offset + 1, length);
    offset += length + 1;
    now += absl::Milliseconds(7);
    const auto packet = penumbra::desktop::ParseRtpPacket(datagram);
    if (!packet.ok()) {
      continue;
    }
    if (packet->payload.size() > datagram.size()) {
      std::abort();
    }
    accepted_bytes += packet->payload.size();
    reorderer.Push(*packet, now, out);
    reorderer.Expire(now, out);
  }
  reorderer.Expire(now + absl::Seconds(10), out);
  if (out.size() > accepted_bytes) {
    std::abort();
  }
}

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  if (size == 0) {
    return 0;
  }
  const std::span<const uint8_t> all(data, size);
  const std::span<const uint8_t> body = all.subspan(1);
  if ((all[0] & 1) == 0) {
    FuzzUrl(std::string_view(reinterpret_cast<const char*>(body.data()),
                             body.size()));
  } else {
    FuzzRtp(body);
  }
  return 0;
}
