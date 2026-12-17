#ifndef PENUMBRA_DESKTOP_UDP_BYTE_STREAM_PROVIDER_H_
#define PENUMBRA_DESKTOP_UDP_BYTE_STREAM_PROVIDER_H_

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/interface/stream_provider.h"

namespace penumbra::desktop {

inline constexpr int64_t kMinUdpReceiveBufferBytes = 65536;
inline constexpr int64_t kMaxUdpReceiveBufferBytes = 67108864;
inline constexpr int64_t kDefaultUdpReceiveBufferBytes = 2097152;
inline constexpr int64_t kMaxUdpJitterBufferMs = 5000;
inline constexpr int64_t kDefaultUdpJitterBufferMs = 200;

struct UdpProviderOptions {
  std::string multicast_interface;
  std::string source_filter;
  int64_t receive_buffer_bytes = kDefaultUdpReceiveBufferBytes;
  int64_t jitter_buffer_ms = kDefaultUdpJitterBufferMs;
};

struct UdpEndpoint {
  bool rtp = false;
  std::string host;
  uint16_t port = 0;
  std::string multicast_interface;
  std::vector<std::string> sources;
  int64_t receive_buffer_bytes = kDefaultUdpReceiveBufferBytes;
  int64_t jitter_buffer_ms = kDefaultUdpJitterBufferMs;
};

[[nodiscard]] absl::StatusOr<UdpEndpoint> ParseUdpUrl(
    std::string_view url, const UdpProviderOptions& defaults,
    const std::vector<ProtocolOption>& options = {});

struct UdpStreamStatistics {
  uint64_t datagrams_received = 0;
  uint64_t datagrams_filtered = 0;
  uint64_t datagrams_malformed = 0;
  uint64_t bytes_delivered = 0;
  uint64_t packets_lost = 0;
  uint64_t packets_reordered = 0;
  uint64_t packets_late = 0;
  uint64_t sequence_resynchronisations = 0;
  uint64_t source_changes = 0;
};

class UdpByteStream : public ByteStream {
 public:
  [[nodiscard]] virtual UdpStreamStatistics Statistics() const = 0;
};

class UdpByteStreamProvider final : public ByteStreamProvider {
 public:
  explicit UdpByteStreamProvider(UdpProviderOptions options = {});

  [[nodiscard]] std::vector<std::string> Schemes() const override;
  absl::StatusOr<std::unique_ptr<ByteStream>> Open(
      ByteStreamRequest request,
      std::shared_ptr<ByteStreamCallbacks> callbacks) override;

 private:
  UdpProviderOptions options_;
};

}

#endif
