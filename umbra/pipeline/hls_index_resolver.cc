#include "umbra/pipeline/hls_index_resolver.h"

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/interface/shared_bytes.h"
#include "umbra/fetch/fetch_types.h"
#include "umbra/manifest/segment_index.h"

namespace umbra::pipeline {
namespace {

class HlsIndexResolver final : public fetch::IndexResolver {
 public:
  explicit HlsIndexResolver(PlaylistIndexParser parser) : parser_(parser) {}

  absl::StatusOr<std::shared_ptr<const manifest::SegmentIndex>> ParseIndex(
      const manifest::IndexLocation& location, const std::string& url,
      const penumbra::SharedBytes& bytes,
      const penumbra::SharedBytes& init_bytes) override {
    static_cast<void>(init_bytes);
    if (location.source != manifest::IndexLocation::Source::kHlsMediaPlaylist) {
      return absl::UnimplementedError("index location is not an HLS playlist");
    }
    if (url.empty()) {
      return absl::InvalidArgumentError("index URL is empty");
    }
    const std::span<const std::uint8_t> data = bytes.span();
    const std::string_view text(reinterpret_cast<const char*>(data.data()),
                                data.size());
    return parser_(text, url);
  }

 private:
  PlaylistIndexParser parser_;
};

}

std::shared_ptr<fetch::IndexResolver> CreateHlsIndexResolver(
    PlaylistIndexParser parser) {
  return std::make_shared<HlsIndexResolver>(parser);
}

}
