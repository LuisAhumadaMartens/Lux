#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string_view>

#include "absl/status/status.h"
#include "penumbra/desktop/srt_byte_stream_provider.h"

namespace {

void FuzzUrl(std::string_view text) {
  const auto endpoint = penumbra::desktop::ParseSrtUrl(
      text, penumbra::desktop::SrtProviderOptions());
  if (!endpoint.ok()) {
    return;
  }
  const bool host_required =
      endpoint->mode != penumbra::desktop::SrtMode::kListener;
  if (endpoint->port == 0 || (host_required && endpoint->host.empty()) ||
      endpoint->latency_ms < penumbra::desktop::kMinSrtLatencyMs ||
      endpoint->latency_ms > penumbra::desktop::kMaxSrtLatencyMs ||
      endpoint->connect_timeout_ms <
          penumbra::desktop::kMinSrtConnectTimeoutMs ||
      endpoint->connect_timeout_ms >
          penumbra::desktop::kMaxSrtConnectTimeoutMs ||
      endpoint->stream_id.size() > penumbra::desktop::kMaxSrtStreamIdBytes) {
    std::abort();
  }
}

void FuzzRejectReason(const std::uint8_t* data, std::size_t size) {
  if (size < sizeof(int)) {
    return;
  }
  int reason = 0;
  std::memcpy(&reason, data, sizeof(reason));
  if (penumbra::desktop::SrtRejectStatus(reason).ok()) {
    std::abort();
  }
}

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  FuzzUrl(std::string_view(reinterpret_cast<const char*>(data), size));
  FuzzRejectReason(data, size);
  return 0;
}
