#include "umbra/source/protocol_options.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "penumbra/interface/stream_provider.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/url_redactor.h"
#include "umbra/settings/setting_parser.h"
#include "umbra/settings/setting_types.h"
#include "umbra/settings/setting_value.h"
#include "umbra/settings/store.h"
#include "umbra/source/credentials.h"
#include "umbra/source/source_error.h"
#include "umbra/source/url.h"

namespace umbra::source {
namespace {

struct ParameterMapping {
  std::string_view parameter;
  std::string_view key;
};

constexpr std::array<ParameterMapping, 6> kSrtParameters = {{
    {.parameter = "mode", .key = "network.srt.mode"},
    {.parameter = "latency", .key = "network.srt.latency_ms"},
    {.parameter = "rcvlatency", .key = "network.srt.latency_ms"},
    {.parameter = "conntimeo", .key = "network.srt.connect_timeout_ms"},
    {.parameter = "pbkeylen", .key = "network.srt.pbkeylen"},
    {.parameter = "streamid", .key = "network.srt.streamid"},
}};

constexpr std::string_view kPassphraseParameter = "passphrase";
constexpr std::string_view kJitterBufferKey =
    "network.protocol.jitter_buffer_ms";
constexpr std::size_t kMinPassphraseBytes = 10;
constexpr std::size_t kMaxPassphraseBytes = 79;

absl::Status Invalid(std::string_view message,
                     std::map<std::string, std::string> context,
                     const base::UrlRedactor& redactor) {
  return MakeSourceError(base::ErrorCode::kSettingsInvalid,
                         absl::StatusCode::kInvalidArgument, message,
                         std::move(context), redactor);
}

const settings::SettingInfo* FindProtocolSetting(
    const settings::Registry& registry, std::string_view key) {
  for (const settings::SettingInfo& info : registry.settings) {
    if (info.name == key) {
      return &info;
    }
  }
  return nullptr;
}

std::vector<std::string_view> ProtocolSettingPrefixes(std::string_view scheme) {
  if (scheme == "srt") {
    return {"network.srt."};
  }
  if (scheme == "udp" || scheme == "rtp") {
    return {"network.udp.", kJitterBufferKey};
  }
  if (scheme == "rtmp" || scheme == "rtmps") {
    return {"network.rtmp."};
  }
  if (scheme == "rtsp" || scheme == "rtsps") {
    return {"network.rtsp.", kJitterBufferKey};
  }
  return {};
}

bool MatchesPrefix(std::string_view name,
                   const std::vector<std::string_view>& prefixes) {
  return std::ranges::any_of(prefixes, [name](std::string_view prefix) {
    return prefix.ends_with('.') ? name.starts_with(prefix) : name == prefix;
  });
}

const ParameterMapping* FindSrtParameter(std::string_view name) {
  for (const ParameterMapping& mapping : kSrtParameters) {
    if (mapping.parameter == name) {
      return &mapping;
    }
  }
  return nullptr;
}

absl::Status AddOption(ProtocolUrlOptions& result,
                       const settings::Registry& registry,
                       const ParameterMapping& mapping, std::string_view name,
                       std::string_view text,
                       const base::UrlRedactor& redactor) {
  const settings::SettingInfo* info =
      FindProtocolSetting(registry, mapping.key);
  if (info == nullptr) {
    return absl::InternalError(
        absl::StrCat("settings schema lacks ", mapping.key));
  }
  absl::StatusOr<settings::Value> value =
      settings::ParseValue(*info, text, redactor);
  if (!value.ok()) {
    return value.status();
  }
  const auto existing =
      std::ranges::find(result.options, mapping.key, &SourceOption::key);
  if (existing == result.options.end()) {
    result.options.push_back(SourceOption{.key = std::string(mapping.key),
                                          .value = *std::move(value)});
    return absl::OkStatus();
  }
  if (existing->value != *value) {
    return Invalid(
        "srt:// URL parameters give conflicting values for one setting",
        {{"setting", std::string(mapping.key)},
         {"parameter", std::string(name)}},
        redactor);
  }
  return absl::OkStatus();
}

absl::Status AddParameter(ProtocolUrlOptions& result,
                          const settings::Registry& registry,
                          std::string_view name, std::string_view encoded,
                          const base::UrlRedactor& redactor) {
  const std::optional<std::string> decoded = PercentDecode(encoded);
  if (!decoded.has_value()) {
    return Invalid("an srt:// URL parameter has a malformed percent escape",
                   {{"parameter", std::string(name)}}, redactor);
  }
  if (name == kPassphraseParameter) {
    if (decoded->size() < kMinPassphraseBytes ||
        decoded->size() > kMaxPassphraseBytes) {
      return Invalid("the srt:// passphrase must be 10 to 79 bytes long",
                     {{"parameter", std::string(name)}}, redactor);
    }
    result.passphrase = *decoded;
    return absl::OkStatus();
  }
  const ParameterMapping* mapping = FindSrtParameter(name);
  if (mapping == nullptr) {
    return Invalid(
        "an srt:// URL parameter is not supported; set the matching "
        "network.srt.* setting instead",
        {{"parameter", std::string(name)}}, redactor);
  }
  return AddOption(result, registry, *mapping, name, *decoded, redactor);
}

}

absl::StatusOr<ProtocolUrlOptions> ExtractProtocolUrlOptions(
    const UrlReference& url, const settings::Registry& registry,
    const base::UrlRedactor& redactor) {
  ProtocolUrlOptions result;
  result.url = url;
  if (url.scheme != "srt" || !url.query.has_value()) {
    return result;
  }
  std::vector<std::string_view> seen;
  for (const std::string_view pair : absl::StrSplit(*url.query, '&')) {
    if (pair.empty()) {
      continue;
    }
    const std::size_t equals = pair.find('=');
    const std::string_view name = pair.substr(0, equals);
    if (equals == std::string_view::npos) {
      return Invalid("an srt:// URL parameter has no value",
                     {{"parameter", std::string(name)}}, redactor);
    }
    if (std::ranges::find(seen, name) != seen.end()) {
      return Invalid("an srt:// URL parameter is given more than once",
                     {{"parameter", std::string(name)}}, redactor);
    }
    seen.push_back(name);
    absl::Status added =
        AddParameter(result, registry, name, pair.substr(equals + 1), redactor);
    if (!added.ok()) {
      return added;
    }
  }
  result.url.query.reset();
  return result;
}

std::vector<SourceOption> CombineSourceOptions(
    std::vector<SourceOption> from_url, std::vector<SourceOption> structured) {
  std::vector<SourceOption> combined = std::move(structured);
  for (SourceOption& option : from_url) {
    const bool overridden = std::ranges::any_of(
        combined,
        [&](const SourceOption& other) { return other.key == option.key; });
    if (!overridden) {
      combined.push_back(std::move(option));
    }
  }
  return combined;
}

std::vector<penumbra::ProtocolOption> ProtocolRequestOptions(
    std::string_view scheme, const settings::Registry& registry,
    const settings::Snapshot* settings,
    const std::vector<SourceOption>& source_options) {
  const std::vector<std::string_view> prefixes =
      ProtocolSettingPrefixes(scheme);
  std::vector<penumbra::ProtocolOption> options;
  if (prefixes.empty()) {
    return options;
  }
  for (std::size_t index = 0; index < registry.settings.size(); ++index) {
    const std::string_view name = registry.settings[index].name;
    if (!MatchesPrefix(name, prefixes)) {
      continue;
    }
    const auto source =
        std::ranges::find(source_options, name, &SourceOption::key);
    if (source != source_options.end()) {
      options.push_back({.key = std::string(name),
                         .value = settings::FormatValue(source->value)});
    } else if (settings != nullptr && settings->IsOverridden(index)) {
      options.push_back(
          {.key = std::string(name),
           .value = settings::FormatValue(settings->GetValue(index))});
    }
  }
  return options;
}

}
