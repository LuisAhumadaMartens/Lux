#ifndef PENUMBRA_DESKTOP_SRT_BYTE_STREAM_PROVIDER_H_
#define PENUMBRA_DESKTOP_SRT_BYTE_STREAM_PROVIDER_H_

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/interface/stream_provider.h"

namespace penumbra::desktop {

inline constexpr int64_t kMinSrtLatencyMs = 20;
inline constexpr int64_t kMaxSrtLatencyMs = 8000;
inline constexpr int64_t kDefaultSrtLatencyMs = 120;
inline constexpr int64_t kMinSrtConnectTimeoutMs = 100;
inline constexpr int64_t kMaxSrtConnectTimeoutMs = 60000;
inline constexpr int64_t kDefaultSrtConnectTimeoutMs = 3000;
inline constexpr size_t kMinSrtPassphraseBytes = 10;
inline constexpr size_t kMaxSrtPassphraseBytes = 79;
inline constexpr size_t kMaxSrtStreamIdBytes = 512;

enum class SrtMode { kCaller, kListener, kRendezvous };

struct SrtProviderOptions {
  SrtMode mode = SrtMode::kCaller;
  int64_t latency_ms = kDefaultSrtLatencyMs;
  int64_t connect_timeout_ms = kDefaultSrtConnectTimeoutMs;
  int pbkeylen = 0;
  std::string stream_id;
};

struct SrtEndpoint {
  SrtMode mode = SrtMode::kCaller;
  std::string host;
  uint16_t port = 0;
  int64_t latency_ms = kDefaultSrtLatencyMs;
  int64_t connect_timeout_ms = kDefaultSrtConnectTimeoutMs;
  int pbkeylen = 0;
  std::string stream_id;
};

[[nodiscard]] absl::StatusOr<SrtEndpoint> ParseSrtUrl(
    std::string_view url, const SrtProviderOptions& defaults,
    const std::vector<ProtocolOption>& options = {});

[[nodiscard]] absl::Status SrtRejectStatus(int reason);

struct SrtStreamStatistics {
  bool connected = false;
  uint64_t bytes_delivered = 0;
  int64_t packets_received = 0;
  int64_t packets_lost = 0;
  int64_t packets_dropped = 0;
  int64_t packets_retransmitted = 0;
  double round_trip_ms = 0;
  double receive_rate_mbps = 0;
  int64_t negotiated_latency_ms = 0;
};

class SrtByteStream : public ByteStream {
 public:
  [[nodiscard]] virtual SrtStreamStatistics Statistics() const = 0;
};

class SrtLibrary;

class SrtByteStreamProvider final : public ByteStreamProvider {
 public:
  explicit SrtByteStreamProvider(SrtProviderOptions options = {});
  ~SrtByteStreamProvider() override;

  SrtByteStreamProvider(const SrtByteStreamProvider&) = delete;
  SrtByteStreamProvider& operator=(const SrtByteStreamProvider&) = delete;

  [[nodiscard]] std::vector<std::string> Schemes() const override;
  absl::StatusOr<std::unique_ptr<ByteStream>> Open(
      ByteStreamRequest request,
      std::shared_ptr<ByteStreamCallbacks> callbacks) override;

 private:
  SrtProviderOptions options_;
  std::shared_ptr<SrtLibrary> library_;
};

}

#endif
