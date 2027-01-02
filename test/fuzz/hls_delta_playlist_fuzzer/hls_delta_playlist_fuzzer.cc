#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "absl/strings/numbers.h"
#include "absl/time/time.h"
#include "umbra/base/time_ticks.h"
#include "umbra/manifest/hls_delivery.h"
#include "umbra/manifest/hls_parser.h"

namespace {

constexpr std::string_view kPlaylistUri = "https://example.test/live.m3u8";
constexpr std::string_view kResponseSeparator = "\n---RESPONSE---\n";
constexpr int kMaxFailures = 8;

umbra::base::TimeTicks ReplayReloadFailures(
    umbra::manifest::HlsDeliveryState& state, std::string_view failures,
    umbra::base::TimeTicks now) {
  for (int attempt = 0; attempt < kMaxFailures && !failures.empty();
       ++attempt) {
    const auto end = failures.find('\n');
    const auto failure = failures.substr(0, end);
    failures.remove_prefix(end == std::string_view::npos ? failures.size()
                                                         : end + 1);
    const auto request = state.NextRequest(kPlaylistUri, now);
    if (failure == "timeout") {
      if (request.blocking) {
        now = now + request.timeout.value_or(absl::ZeroDuration());
        static_cast<void>(state.OnBlockingTimeout());
      } else {
        state.OnTransportFailure();
      }
      continue;
    }
    int status = 0;
    if (failure.size() == 3 && absl::SimpleAtoi(failure, &status) &&
        status >= 400 && status <= 599) {
      now = now + state.OnHttpFailure(status).delay;
    }
  }
  return now;
}

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::string_view input(reinterpret_cast<const char*>(data), size);
  constexpr std::string_view separator = "\n---DELTA---\n";
  const std::size_t split = input.find(separator);
  if (split == std::string_view::npos) {
    static_cast<void>(umbra::manifest::SummarizeHlsPlaylist(input));
    static_cast<void>(umbra::manifest::StripHlsDeliveryDirectives(input));
    return 0;
  }
  const std::string_view held = input.substr(0, split);
  std::string_view reply = input.substr(split + separator.size());
  const auto response = reply.find(kResponseSeparator);
  std::string_view failures;
  if (response != std::string_view::npos) {
    failures = reply.substr(0, response);
    reply.remove_prefix(response + kResponseSeparator.size());
  }
  const auto merged = umbra::manifest::MergeHlsDeltaPlaylist(held, reply);
  if (merged.ok() &&
      merged->outcome == umbra::manifest::HlsDeltaMergeOutcome::kMerged) {
    static_cast<void>(umbra::manifest::ParseHlsMediaPlaylist(merged->text));
  }
  umbra::manifest::HlsDeliveryState state;
  auto now = umbra::base::TimeTicks::FromSinceOrigin(absl::Seconds(1));
  static_cast<void>(state.OnPlaylist(std::string(held), now));
  now = ReplayReloadFailures(state, failures, now);
  static_cast<void>(state.NextRequest(kPlaylistUri, now));
  static_cast<void>(state.OnPlaylist(std::string(reply), now));
  static_cast<void>(state.NextRequest(kPlaylistUri, now));
  return 0;
}
