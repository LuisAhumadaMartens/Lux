#ifndef UMBRA_MANIFEST_DASH_URL_PARAM_H_
#define UMBRA_MANIFEST_DASH_URL_PARAM_H_

#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "umbra/manifest/presentation.h"

namespace umbra::manifest {

inline constexpr std::string_view kDashStatePrefix = "urn:mpeg:dash:state:";

using DashStateLookup =
    std::function<std::optional<std::string>(std::string_view name)>;

[[nodiscard]] std::string ExpandDashQueryTemplate(const DashRequestParam& param,
                                                  std::string_view mpd_url,
                                                  const DashStateLookup& state);

[[nodiscard]] std::string AppendDashQuery(std::string_view uri,
                                          std::string_view query);

[[nodiscard]] std::string DashRequestUri(
    std::string_view uri, const std::optional<DashRequestParam>& param,
    std::string_view request, std::string_view mpd_url,
    const DashStateLookup& state);

}

#endif
