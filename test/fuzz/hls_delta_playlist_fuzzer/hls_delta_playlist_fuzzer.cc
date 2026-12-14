#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "absl/time/time.h"
#include "umbra/base/time_ticks.h"
#include "umbra/manifest/hls_delivery.h"
#include "umbra/manifest/hls_parser.h"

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
  const std::string_view delta = input.substr(split + separator.size());
  const auto merged = umbra::manifest::MergeHlsDeltaPlaylist(held, delta);
  if (merged.ok() &&
      merged->outcome == umbra::manifest::HlsDeltaMergeOutcome::kMerged) {
    static_cast<void>(umbra::manifest::ParseHlsMediaPlaylist(merged->text));
  }
  umbra::manifest::HlsDeliveryState state;
  const auto start = umbra::base::TimeTicks::FromSinceOrigin(absl::Seconds(1));
  static_cast<void>(state.OnPlaylist(std::string(held), start));
  static_cast<void>(state.NextRequest("https://example.test/live.m3u8", start));
  static_cast<void>(state.OnPlaylist(std::string(delta), start));
  static_cast<void>(state.NextRequest("https://example.test/live.m3u8", start));
  return 0;
}
