#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string_view>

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

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  FuzzUrl(std::string_view(reinterpret_cast<const char*>(data), size));
  return 0;
}
