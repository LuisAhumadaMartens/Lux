#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "fuzz_target.h"
#include "penumbra/protocol/rtp_depacketiser.h"
#include "penumbra/protocol/rtsp_auth.h"
#include "penumbra/protocol/rtsp_client.h"
#include "penumbra/protocol/rtsp_message.h"
#include "penumbra/protocol/sdp.h"

namespace {

class FuzzDigestHasher final : public penumbra::protocol::DigestHasher {
 public:
  std::optional<std::vector<std::uint8_t>> Hash(
      penumbra::protocol::DigestHashFunction function,
      std::span<const std::uint8_t> data) override {
    std::vector<std::uint8_t> bytes(
        function == penumbra::protocol::DigestHashFunction::kMd5 ? 16 : 32);
    for (std::size_t i = 0; i < data.size(); ++i) {
      bytes[i % bytes.size()] ^= data[i];
    }
    return bytes;
  }
};

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::span<const std::uint8_t> input(data, size);
  const std::string_view text(reinterpret_cast<const char*>(data), size);

  const auto session = penumbra::protocol::ParseSdp(text);
  if (session.has_value()) {
    for (const auto& media : session->media) {
      for (const std::uint8_t payload_type : media.payload_types) {
        static_cast<void>(
            penumbra::protocol::DescribeRtpPayload(media, payload_type));
      }
      static_cast<void>(penumbra::protocol::ResolveControlUrl(
          "rtsp://host/base", media.control));
    }
  }
  static_cast<void>(penumbra::protocol::ChooseAuthChallenge({text}));

  penumbra::protocol::RtspStreamParser parser;
  parser.Feed(input);
  while (parser.Next().has_value()) {
  }

  penumbra::protocol::RtspClientConfig config;
  config.url = "rtsp://host/stream";
  config.client_port_base = 40000;
  config.credentials = penumbra::protocol::RtspCredentials("user", "pass");
  config.client_nonce = "nonce";
  config.digest_hasher = std::make_shared<FuzzDigestHasher>();
  penumbra::protocol::RtspClient client(config);
  client.Start(0);
  static_cast<void>(client.TakeActions());
  std::size_t offset = 0;
  std::int64_t now_us = 0;
  while (offset < input.size()) {
    const std::size_t length = std::min<std::size_t>(
        input[offset] + std::size_t{1}, input.size() - offset - 1);
    client.OnControlBytes(input.subspan(offset + 1, length), now_us);
    offset += length + 1;
    now_us += 1000000;
    client.OnTick(now_us);
    static_cast<void>(client.TakeActions());
  }
  client.Stop(now_us);
  return 0;
}
