#ifndef PENUMBRA_DESKTOP_RTMP_BYTE_STREAM_PROVIDER_H_
#define PENUMBRA_DESKTOP_RTMP_BYTE_STREAM_PROVIDER_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/interface/stream_provider.h"
#include "penumbra/protocol/rtmp.h"

namespace penumbra::desktop {

inline constexpr int64_t kMinRtmpConnectTimeoutMs = 1;
inline constexpr int64_t kMaxRtmpConnectTimeoutMs = 600000;
inline constexpr int64_t kDefaultRtmpConnectTimeoutMs = 10000;

struct RtmpProviderOptions {
  int64_t connect_timeout_ms = kDefaultRtmpConnectTimeoutMs;
  std::optional<std::string> ca_bundle_path;
};

[[nodiscard]] absl::StatusOr<RtmpProviderOptions> ApplyRtmpOptions(
    RtmpProviderOptions defaults, const std::vector<ProtocolOption>& options);

struct RtmpStreamStatistics {
  protocol::RtmpStats protocol;
  bool playing = false;
  uint64_t bytes_delivered = 0;
};

class RtmpByteStream : public ByteStream {
 public:
  [[nodiscard]] virtual RtmpStreamStatistics Statistics() const = 0;
};

class RtmpByteStreamProvider final : public ByteStreamProvider {
 public:
  explicit RtmpByteStreamProvider(RtmpProviderOptions options = {});

  [[nodiscard]] std::vector<std::string> Schemes() const override;
  absl::StatusOr<std::unique_ptr<ByteStream>> Open(
      ByteStreamRequest request,
      std::shared_ptr<ByteStreamCallbacks> callbacks) override;

 private:
  RtmpProviderOptions options_;
};

}

#endif
