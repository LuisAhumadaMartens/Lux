#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "umbra/manifest/dash_url_param.h"
#include "umbra/manifest/presentation.h"
#include "umbra/manifest/url_template.h"

namespace {

void FuzzQueryTemplate(std::string_view input) {
  const std::size_t split = input.find('\n');
  umbra::manifest::DashRequestParam param;
  param.query_template = std::string(input.substr(0, split));
  param.use_mpd_url_query = (input.size() % 2) == 0;
  param.include_in_requests = {"altmpd"};
  const std::string_view mpd_url = split == std::string_view::npos
                                       ? std::string_view()
                                       : input.substr(split + 1);
  const umbra::manifest::DashStateLookup state =
      [&](std::string_view name) -> std::optional<std::string> {
    if (name.size() % 3 == 0) {
      return std::nullopt;
    }
    return std::string(name.substr(0, name.size() % 7));
  };
  static_cast<void>(
      umbra::manifest::ExpandDashQueryTemplate(param, mpd_url, state));
  static_cast<void>(umbra::manifest::DashRequestUri(mpd_url, param, "altmpd",
                                                    mpd_url, state));
}

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::string_view input(reinterpret_cast<const char*>(data), size);
  const auto url_template = umbra::manifest::UrlTemplate::Parse(input);
  if (url_template.ok()) {
    const umbra::manifest::TemplateValues values{
        .number = static_cast<std::int64_t>(size),
        .time = static_cast<std::int64_t>(size) * 17,
        .bandwidth = static_cast<std::int64_t>(size) * 31,
        .representation_id = input};
    static_cast<void>(url_template->Expand(values));
  }
  FuzzQueryTemplate(input);
  return 0;
}
