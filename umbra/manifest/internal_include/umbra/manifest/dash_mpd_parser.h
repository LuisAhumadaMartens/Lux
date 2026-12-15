#ifndef UMBRA_MANIFEST_DASH_MPD_PARSER_H_
#define UMBRA_MANIFEST_DASH_MPD_PARSER_H_

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "penumbra/interface/media_time.h"
#include "umbra/manifest/presentation.h"

namespace umbra::manifest {

inline constexpr std::size_t kDefaultDashMpdMaxBytes = 16'777'216;
inline constexpr std::size_t kDefaultDashListMpdMaxBytes = 1'048'576;
inline constexpr std::string_view kDashAlternativeMpdReplaceScheme =
    "urn:mpeg:dash:event:alternativeMPD:replace:2025";
inline constexpr std::string_view kDashCallbackScheme =
    "urn:mpeg:dash:event:callback:2015";

struct DashListPeriod {
  std::string id;
  std::string imported_mpd;
  penumbra::TimeDelta duration = penumbra::TimeDelta::Unknown();
  std::optional<penumbra::TimeDelta> earliest_resolution_offset;
  std::vector<DashCallbackEvent> callbacks;

  friend bool operator==(const DashListPeriod&,
                         const DashListPeriod&) = default;
};

struct DashListMpd {
  std::vector<DashListPeriod> periods;
  std::vector<std::string> warnings;
};

struct DashParseOptions {
  std::size_t max_bytes = kDefaultDashMpdMaxBytes;
  bool low_latency = true;
};

[[nodiscard]] absl::StatusOr<Presentation> ParseDashMpd(
    std::string_view xml, std::size_t max_bytes = kDefaultDashMpdMaxBytes);
[[nodiscard]] absl::StatusOr<Presentation> ParseDashMpd(
    std::string_view xml, std::string_view manifest_url,
    std::size_t max_bytes = kDefaultDashMpdMaxBytes);
[[nodiscard]] absl::StatusOr<Presentation> ParseDashMpd(
    std::string_view xml, std::string_view manifest_url,
    const DashParseOptions& options);
[[nodiscard]] absl::StatusOr<DashListMpd> ParseDashListMpd(
    std::string_view xml, std::string_view list_url,
    std::size_t max_bytes = kDefaultDashListMpdMaxBytes);

}

#endif
