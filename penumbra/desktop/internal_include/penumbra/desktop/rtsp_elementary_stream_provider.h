#ifndef PENUMBRA_DESKTOP_RTSP_ELEMENTARY_STREAM_PROVIDER_H_
#define PENUMBRA_DESKTOP_RTSP_ELEMENTARY_STREAM_PROVIDER_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/interface/crypto_provider.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/interface/stream_provider.h"
#include "penumbra/protocol/rtp_depacketiser.h"
#include "penumbra/protocol/rtsp_client.h"

namespace penumbra::desktop {

inline constexpr int64_t kMinRtspConnectTimeoutMs = 1;
inline constexpr int64_t kMaxRtspConnectTimeoutMs = 600000;
inline constexpr int64_t kDefaultRtspConnectTimeoutMs = 10000;
inline constexpr int64_t kMaxRtspJitterBufferMs = 5000;
inline constexpr int64_t kDefaultRtspJitterBufferMs = 200;
inline constexpr int64_t kMinRtspUdpFallbackTimeoutMs = 500;
inline constexpr int64_t kMaxRtspUdpFallbackTimeoutMs = 30000;
inline constexpr int64_t kDefaultRtspUdpFallbackTimeoutMs = 3000;
inline constexpr uint16_t kDefaultRtspPort = 554;

struct RtspProviderOptions {
  int64_t connect_timeout_ms = kDefaultRtspConnectTimeoutMs;
  int64_t jitter_buffer_ms = kDefaultRtspJitterBufferMs;
  protocol::RtspTransportMode transport = protocol::RtspTransportMode::kAuto;
  int64_t udp_fallback_timeout_ms = kDefaultRtspUdpFallbackTimeoutMs;
  std::shared_ptr<CryptoProvider> crypto;
};

struct RtspUrl {
  std::string host;
  uint16_t port = kDefaultRtspPort;
  std::string url;
  std::optional<Credential> credential;
};

[[nodiscard]] absl::StatusOr<RtspUrl> ParseRtspUrl(std::string_view url);

[[nodiscard]] absl::StatusOr<RtspProviderOptions> ApplyRtspOptions(
    RtspProviderOptions defaults, const std::vector<ProtocolOption>& options);

[[nodiscard]] absl::StatusOr<StreamInfo> RtspTrackStreamInfo(
    const protocol::RtspTrack& track);

[[nodiscard]] EncodedSample RtspTrackSample(
    const StreamInfo& stream, const protocol::DepacketisedUnit& unit,
    int64_t track_time_us);

[[nodiscard]] absl::Status RtspFailureStatus(protocol::RtspErrorKind error,
                                             int status);

struct RtspStreamStatistics {
  bool playing = false;
  bool udp = false;
  uint64_t samples_delivered = 0;
  uint64_t bytes_delivered = 0;
  uint64_t rtp_packets = 0;
  uint64_t rtcp_packets = 0;
  uint64_t packets_lost = 0;
  uint64_t damaged_units = 0;
};

class RtspElementaryStream : public ElementaryStream {
 public:
  [[nodiscard]] virtual RtspStreamStatistics Statistics() const = 0;
};

class RtspElementaryStreamProvider final : public ElementaryStreamProvider {
 public:
  explicit RtspElementaryStreamProvider(RtspProviderOptions options = {});

  [[nodiscard]] std::vector<std::string> Schemes() const override;

  absl::StatusOr<std::unique_ptr<ElementaryStream>> Open(
      ElementaryStreamRequest request,
      std::shared_ptr<ElementaryStreamCallbacks> callbacks) override;

 private:
  RtspProviderOptions options_;
};

}

#endif
