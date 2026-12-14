#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "fuzz_target.h"
#include "penumbra/protocol/amf0.h"
#include "penumbra/protocol/rtmp.h"

namespace {

std::vector<uint8_t> ServerBlock(std::span<const uint8_t> client_hello) {
  std::vector<uint8_t> block;
  block.push_back(3);
  for (std::size_t i = 0; i < penumbra::protocol::kRtmpHandshakeSize; ++i) {
    block.push_back(static_cast<uint8_t>(i));
  }
  block.insert(block.end(), client_hello.begin() + 1, client_hello.end());
  return block;
}

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::span<const std::uint8_t> input(data, size);
  static_cast<void>(penumbra::protocol::ParseRtmpUrl(
      std::string_view(reinterpret_cast<const char*>(data), size)));
  static_cast<void>(penumbra::protocol::ReadAmf0Values(input));

  penumbra::protocol::RtmpPlayConfig config;
  config.app = "live";
  config.stream = "stream";
  config.tc_url = "rtmp://host/live";
  penumbra::protocol::RtmpPlayClient client(config);
  client.Start();
  const std::vector<uint8_t> hello = client.TakeOutput();
  if (!client.Receive(ServerBlock(hello))) {
    return 0;
  }
  static_cast<void>(client.TakeOutput());
  std::size_t offset = 0;
  while (offset < input.size() && !client.Finished()) {
    const std::size_t length = std::min<std::size_t>(
        input[offset] + std::size_t{1}, input.size() - offset - 1);
    if (length == 0) {
      break;
    }
    static_cast<void>(client.Receive(input.subspan(offset + 1, length)));
    offset += length + 1;
    static_cast<void>(client.TakeOutput());
    static_cast<void>(client.TakeFlv());
  }
  return 0;
}
