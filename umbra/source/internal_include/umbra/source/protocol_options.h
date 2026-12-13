#ifndef UMBRA_SOURCE_PROTOCOL_OPTIONS_H_
#define UMBRA_SOURCE_PROTOCOL_OPTIONS_H_

#include <optional>
#include <string>
#include <vector>

#include "absl/status/statusor.h"
#include "umbra/base/url_redactor.h"
#include "umbra/settings/setting_types.h"
#include "umbra/source/url.h"

namespace umbra::source {

struct SourceOption {
  std::string key;
  settings::Value value;

  friend bool operator==(const SourceOption&, const SourceOption&) = default;
};

struct ProtocolUrlOptions {
  UrlReference url;
  std::vector<SourceOption> options;
  std::optional<std::string> passphrase;
};

[[nodiscard]] absl::StatusOr<ProtocolUrlOptions> ExtractProtocolUrlOptions(
    const UrlReference& url, const settings::Registry& registry,
    const base::UrlRedactor& redactor);

[[nodiscard]] std::vector<SourceOption> CombineSourceOptions(
    std::vector<SourceOption> from_url, std::vector<SourceOption> structured);

}

#endif
